#include <VolumeStorage.h>
#include <SDCardManager.h>
#include <BoardConfig.h>
#include <cstring>
#include <utility>
#include <algorithm>
#include <cerrno>
#include <ResourceCoordinator.h>
#ifndef FREEINK_HOST
#include <sys/stat.h>
#include <dirent.h>
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>
#include "InternalFile.h"
#endif
#ifdef FREEINK_HOST
#include <LittleFS.h>
#define INTERNAL_FS LittleFS
#elif FREEINK_INTERNAL_FAT
#include <FFat.h>
#include <esp_vfs_fat.h>
#include <ff.h>
#define INTERNAL_FS FFat
#endif

#ifdef FREEINK_HOST
namespace freeink::host { bool allocationSpace(bool, uint64_t&, uint32_t&); }
#endif
namespace freeink {
namespace {
using Lock = std::lock_guard<std::recursive_mutex>; StorageIoStats io[2];
#if FREEINK_DEVICE_READ_PICO
StorageVolume sessionVolume = StorageVolume::Tf;
#endif
VolumeStorage::ReclaimOne reclaimOne = nullptr;
constexpr uint64_t progressFloor = 256 * 1024;
bool protectedWrite(WriteUse use) { return use != WriteUse::Ordinary && use != WriteUse::Database; }
uint64_t roundClusters(uint64_t size, uint32_t unit) { return ((size + unit - 1) / unit) * unit; }
bool room(StorageVolume volume, uint64_t growth, uint32_t& unit, unsigned extraClusters = 0) {
  uint64_t available;
  do {
    if (!VolumeStorage::instance().space(volume, available, unit)) { errno = EIO; return false; }
    if (available >= progressFloor + roundClusters(growth, unit) + uint64_t(extraClusters)*unit) return true;
  } while (reclaimOne && reclaimOne(volume));
  errno = ENOSPC;
  return false;
}
bool readAllowed(StorageVolume v){return !resources::Coordinator::readOnlyTask() || v==StorageVolume::Tf;}
bool writeAllowed(){return !resources::Coordinator::readOnlyTask();}
}
bool VolumeStorage::parallelReadSafe() {
#if FREEINK_HOST || (FREEINK_MCU_S31 && FREEINK_SD_SDMMC)
  return true;
#else
  return false;
#endif
}
StorageIoStats storageIoStats(StorageVolume v){Lock lock(storageMutex());return io[unsigned(v)];}
void storageCacheHit(StorageVolume v){Lock lock(storageMutex());++io[unsigned(v)].cacheHits;}
std::recursive_mutex& storageMutex() { static std::recursive_mutex mutex; return mutex; }
VolumeStorage& VolumeStorage::instance() { static VolumeStorage storage; return storage; }
void VolumeStorage::pollRemovable() {
#if FREEINK_DEVICE_READ_PICO && !defined(FREEINK_HOST)
  Lock lock(storageMutex());
  const auto tf = unsigned(StorageVolume::Tf);
  const bool wasReady=SdMan.ready();
  SdMan.pollMedia(!reserved_[tf] && !users_[tf]);
  if (wasReady!=SdMan.ready()) ++mediaGeneration_;
#endif
}
bool VolumeStorage::begin() {
  mount(StorageVolume::Internal);
  mount(StorageVolume::Tf);
#if FREEINK_DEVICE_READ_PICO
  sessionVolume = defaultVolume();
#endif
  return ready();
}
bool VolumeStorage::mount(StorageVolume volume) {
  Lock lock(storageMutex());
  if(!supported(volume) || !writeAllowed())return false;
  if (reserved_[unsigned(volume)] || users_[unsigned(volume)]) return false;
  ++mediaGeneration_;
  if (volume == StorageVolume::Tf) return SdMan.begin();
#ifdef INTERNAL_FS
  // Never format when mounting fails. Images are prepared explicitly off-device.
  internalReady_ = INTERNAL_FS.begin(false, "/internal", 24, "storage");
#endif
  return internalReady_;
}
bool VolumeStorage::supported(StorageVolume volume) {
  if (volume==StorageVolume::Tf) {
    return BoardConfig::ACTIVE.sd.cs>=0 || BoardConfig::ACTIVE.sdmmc.busWidth!=0;
  }
#ifdef INTERNAL_FS
  return volume==StorageVolume::Internal;
#else
  return false;
#endif
}
StorageVolume VolumeStorage::contentVolume() {
#if FREEINK_DEVICE_READ_PICO
  return sessionVolume;
#else
  return supported(StorageVolume::Tf) ? StorageVolume::Tf : StorageVolume::Internal;
#endif
}
void VolumeStorage::restoreContentVolume(StorageVolume volume) {
#if FREEINK_DEVICE_READ_PICO
  sessionVolume = volume;
#else
  (void)volume;
#endif
}
const char* VolumeStorage::root(StorageVolume volume) {
  return volume==StorageVolume::Tf ? "/tf" : "/internal";
}
bool VolumeStorage::ready(StorageVolume volume) const {
  Lock lock(storageMutex());
  return supported(volume) && !reserved_[unsigned(volume)] && (volume == StorageVolume::Tf ? SdMan.ready() : internalReady_);
}
StorageVolume VolumeStorage::defaultVolume() const {
  return ready(StorageVolume::Tf) ? StorageVolume::Tf : StorageVolume::Internal;
}
StoragePath VolumeStorage::resolve(const char* name) const {
  StoragePath result;
  if (!name || name[0] != '/' || strlen(name) > 255 || strchr(name, '\\')) return result;
  result.volume = defaultVolume();
  if (!strncmp(name, "/internal", 9) && (!name[9] || name[9] == '/')) {
    result.volume = StorageVolume::Internal; name += 9;
  } else if (!strncmp(name, "/tf", 3) && (!name[3] || name[3] == '/')) {
    result.volume = StorageVolume::Tf; name += 3;
  }
  result.path = *name ? name : "/";
  for (size_t start = 1; start < result.path.size();) {
    auto end = result.path.find('/', start);
    auto part = result.path.substr(start, end == std::string::npos ? end : end-start);
    if (part.empty() || part == "." || part == "..") return result;
    if (end == std::string::npos) break;
    start = end+1;
  }
  result.valid = true; return result;
}
void VolumeStorage::setCacheReclaimer(ReclaimOne callback) {
  Lock lock(storageMutex());
  reclaimOne = callback;
}
bool VolumeStorage::space(StorageVolume volume, uint64_t& available, uint32_t& unit) const {
  Lock lock(storageMutex());
  if (!ready(volume)) return false;
#ifdef FREEINK_HOST
  return host::allocationSpace(volume == StorageVolume::Internal, available, unit);
#else
  if (volume == StorageVolume::Tf) return SdMan.allocationSpace(available, unit);
#if FREEINK_INTERNAL_FAT
  // Internal FAT is mounted first. TF uses SdFat, independent of IDF FatFs.
  // Confirm its geometry against the named VFS mount before admitting growth.
  FATFS* fs = nullptr;
  DWORD count = 0;
  uint64_t total = 0;
  if (esp_vfs_fat_info("/internal", &total, &available) != ESP_OK ||
      f_getfree("0:", &count, &fs) != FR_OK || !fs) return false;
#if FF_MAX_SS == FF_MIN_SS
  unit = uint32_t(fs->csize) * FF_MIN_SS;
#else
  unit = uint32_t(fs->csize) * fs->ssize;
#endif
  return unit && total == uint64_t(fs->n_fatent - 2) * unit && available == uint64_t(count) * unit;
#else
  return false;
#endif
#endif
}
StorageFile VolumeStorage::open(const char* name, oflag_t flags, WriteUse use) {
  Lock lock(storageMutex()); StorageFile file;
  auto p = resolve(name); if (!p.valid || !ready(p.volume)) return file;
  if(!readAllowed(p.volume) || (!writeAllowed() && (flags&(O_ACCMODE|O_CREAT|O_TRUNC|O_APPEND))))return file;
  file.use_ = use;
  if (protectedWrite(use)) {
    const bool creates = (flags & O_CREAT) && !exists(name);
    if (creates && !room(p.volume, 0, file.cluster_, 1)) { file.writeError_ = errno; return file; }
  }
  if (p.volume == StorageVolume::Tf) file.sd_ = SdMan.open(p.path.c_str(), flags);
#ifdef INTERNAL_FS
  else {
#ifdef FREEINK_HOST
    const bool exists = INTERNAL_FS.exists(p.path.c_str());
    if ((!exists && !(flags & O_CREAT)) || (exists && (flags & O_EXCL) && (flags & O_CREAT))) return file;
    const bool write = (flags & O_ACCMODE) != O_RDONLY;
    const char* mode = !write ? "r" : (flags & O_APPEND) ? "a+" :
      ((flags & O_TRUNC) || !exists) ? "w+" : "r+";
    file.flash_ = INTERNAL_FS.open(p.path.c_str(), mode);
#else
    auto handle = detail::openInternal(("/internal" + p.path).c_str(), flags);
    file.descriptor_ = handle.descriptor;
    file.directory_ = handle.directory;
#endif
    file.path_ = p.path;
  }
#endif
  file.adopt(p.volume,flags);
  if (file && protectedWrite(use)) file.allocated_ = file.size();
  return file;
}
bool VolumeStorage::exists(const char* name) {
  Lock lock(storageMutex()); auto p = resolve(name); if (!p.valid || !ready(p.volume)) return false;
  if(!readAllowed(p.volume))return false;
  if (p.volume == StorageVolume::Tf) return SdMan.exists(p.path.c_str());
#ifdef INTERNAL_FS
#ifdef FREEINK_HOST
  return INTERNAL_FS.exists(p.path.c_str());
#else
  return detail::internalExists(("/internal" + p.path).c_str());
#endif
#else
  return false;
#endif
}
bool VolumeStorage::remove(const char* name) {
  if(!writeAllowed())return false;
  Lock lock(storageMutex()); auto p = resolve(name); if (!p.valid || !ready(p.volume) || p.path == "/") return false;
  if (p.volume == StorageVolume::Tf) return SdMan.remove(p.path.c_str());
#ifdef INTERNAL_FS
  return INTERNAL_FS.remove(p.path.c_str());
#else
  return false;
#endif
}
bool VolumeStorage::rename(const char* from, const char* to) {
  if(!writeAllowed())return false;
  Lock lock(storageMutex()); auto a = resolve(from), b = resolve(to);
  if (!a.valid || !b.valid || a.volume != b.volume || !ready(a.volume) || a.path == "/" || b.path == "/") return false;
  if (a.volume == StorageVolume::Tf) return SdMan.rename(a.path.c_str(), b.path.c_str());
#ifdef INTERNAL_FS
  return INTERNAL_FS.rename(a.path.c_str(), b.path.c_str());
#else
  return false;
#endif
}
bool VolumeStorage::ensureDirectoryExists(const char* name, WriteUse use) {
  if(!writeAllowed())return false;
  Lock lock(storageMutex()); auto p = resolve(name); if (!p.valid || !ready(p.volume)) return false;
  if (!protectedWrite(use) && p.volume == StorageVolume::Tf) return SdMan.ensureDirectoryExists(p.path.c_str());
  for (size_t end = 1; end <= p.path.size(); ++end) {
    if (end != p.path.size() && p.path[end] != '/') continue;
    auto part = p.path.substr(0, end);
    if (exists((root(p.volume) + part).c_str())) continue;
    uint32_t unit;
    if (protectedWrite(use) && !room(p.volume, 0, unit, 2)) return false;
    if (p.volume == StorageVolume::Tf) {
      if (!SdMan.ensureDirectoryExists(part.c_str())) return false;
    }
#ifdef INTERNAL_FS
    else if (!INTERNAL_FS.mkdir(part.c_str())) return false;
#else
    else return false;
#endif
  }
  return true;
}
uint32_t VolumeStorage::openFiles(StorageVolume volume) const { Lock lock(storageMutex()); return users_[unsigned(volume)]; }
bool VolumeStorage::reserved(StorageVolume volume) const { Lock lock(storageMutex()); return reserved_[unsigned(volume)]; }
bool VolumeStorage::reserve(StorageVolume volume) {
  Lock lock(storageMutex());
  if(!writeAllowed())return false;
  if (!ready(volume) || users_[unsigned(volume)]) return false;
  ++mediaGeneration_;
  reserved_[unsigned(volume)] = true;
#ifdef INTERNAL_FS
  if (volume == StorageVolume::Internal) { INTERNAL_FS.end(); internalReady_ = false; }
#endif
  return true;
}
void VolumeStorage::release(StorageVolume volume) { Lock lock(storageMutex()); if(writeAllowed())reserved_[unsigned(volume)] = false; }
void StorageFile::adopt(StorageVolume volume, oflag_t flags) {
  volume_ = volume; flags_ = flags;
  counted_ = volume == StorageVolume::Tf ? bool(sd_) : (bool(flash_) || descriptor_ >= 0 || directory_);
  if (counted_) {++VolumeStorage::instance().users_[unsigned(volume_)];++io[unsigned(volume_)].opens;}
}
bool StorageFile::valid() const {
  return counted_ && readAllowed(volume_) && (writeAllowed() || (flags_&O_ACCMODE)==O_RDONLY) && VolumeStorage::instance().ready(volume_) &&
    (volume_ == StorageVolume::Tf ? bool(sd_) : (bool(flash_) || descriptor_ >= 0 || directory_));
}
StorageFile::StorageFile(StorageFile&& other) { *this = std::move(other); }
StorageFile& StorageFile::operator=(StorageFile&& other) {
  if (&other == this) return *this;
  Lock lock(storageMutex()); close();
  use_ = other.use_; allocated_ = other.allocated_; cluster_ = other.cluster_; writeError_ = other.writeError_;
  sd_ = std::move(other.sd_); flash_ = std::move(other.flash_);
  descriptor_ = other.descriptor_; other.descriptor_ = -1; path_ = std::move(other.path_);
  directory_=other.directory_;other.directory_=nullptr;iterationError_=other.iterationError_;
  volume_ = other.volume_; flags_ = other.flags_; counted_ = other.counted_; other.counted_ = false;
  return *this;
}
StorageFile::operator bool() const { Lock lock(storageMutex()); return valid(); }
bool StorageFile::isDirectory() const { Lock lock(storageMutex()); return valid() && (volume_ == StorageVolume::Tf ? sd_.isDirectory() : (directory_ || flash_.isDirectory())); }
void StorageFile::close() {
  Lock lock(storageMutex());
  if (!counted_) return;
  if(!readAllowed(volume_) || (!writeAllowed() && (flags_&O_ACCMODE)!=O_RDONLY))return;
  if (volume_ == StorageVolume::Tf) sd_.close(); else flash_.close();
#ifndef FREEINK_HOST
  if (descriptor_ >= 0) ::close(descriptor_);
  if(directory_)closedir(static_cast<DIR*>(directory_));
#endif
  descriptor_ = -1;directory_=nullptr;iterationError_=false;
  --VolumeStorage::instance().users_[unsigned(volume_)]; counted_ = false;
}
int StorageFile::read(void* data, size_t length) {
  Lock lock(storageMutex()); if (!valid() || !data || (flags_ & O_ACCMODE) == O_WRONLY) return -1;
  ++io[unsigned(volume_)].reads;int n;
#ifndef FREEINK_HOST
  if(descriptor_>=0)n=::read(descriptor_,data,length);
  else
#endif
  n=volume_==StorageVolume::Tf?sd_.read(data,length):int(flash_.read(static_cast<uint8_t*>(data),length));
  if(n>0)io[unsigned(volume_)].bytesRead+=n;return n;
}
int StorageFile::read() { uint8_t b; return read(&b,1) == 1 ? b : -1; }
size_t StorageFile::write(const void* data, size_t length) {
  if(!writeAllowed())return 0;
  Lock lock(storageMutex()); if (!valid() || !data || (flags_ & O_ACCMODE) == O_RDONLY) return 0;
  uint64_t position = 0;
  if (protectedWrite(use_)) {
    position = (flags_ & O_APPEND) ? size() : curPosition();
    if (!cluster_) {
      uint64_t available;
      if (!VolumeStorage::instance().space(volume_, available, cluster_)) { writeError_ = EIO; return 0; }
    }
    uint64_t end = position + length, occupied = roundClusters(allocated_, cluster_);
    if (end > occupied && !room(volume_, end - occupied, cluster_)) { writeError_ = errno; return 0; }
  }
  size_t written;
  errno = 0;
#ifndef FREEINK_HOST
  if (descriptor_ >= 0) {
    if (flags_ & O_APPEND) lseek(descriptor_,0,SEEK_END);
    auto n = ::write(descriptor_,data,length);
    written = n > 0 ? size_t(n) : 0;
  } else
#endif
  written = volume_ == StorageVolume::Tf ? sd_.write(data,length) : flash_.write(static_cast<const uint8_t*>(data),length);
  if (protectedWrite(use_)) allocated_ = std::max(allocated_, position + written);
  io[unsigned(volume_)].written[unsigned(use_)] += written;
  if (written != length) writeError_ = errno == ENOSPC ? ENOSPC : EIO;
  return written;
}
bool StorageFile::seekSet(uint64_t position) {
  Lock lock(storageMutex()); if (!valid()) return false;
  #ifndef FREEINK_HOST
  if (descriptor_ >= 0) return position <= INT32_MAX && lseek(descriptor_,position,SEEK_SET)>=0;
  #endif
  return volume_ == StorageVolume::Tf ? sd_.seekSet(position) : position <= UINT32_MAX && flash_.seek(uint32_t(position));
}
bool StorageFile::optimizeReadSeeks() {
  Lock lock(storageMutex());
  if(!valid() || volume_!=StorageVolume::Tf || (flags_&O_ACCMODE)!=O_RDONLY ||
      sd_.isDirectory() || sd_.fileSize()>64*1024*1024)return false;
#ifdef FREEINK_HOST
  return false; // POSIX seeks already have constant cost; no FAT chain exists.
#else
  // The driver verifies every cluster and only then sets its contiguous flag.
  // Fragmented files keep the normal checked seek path; no file is rewritten.
  return sd_.contiguousRange(nullptr,nullptr);
#endif
}
uint64_t StorageFile::curPosition() const {
  Lock lock(storageMutex()); if (!valid()) return 0;
#ifndef FREEINK_HOST
  if (descriptor_ >= 0) { auto n=lseek(descriptor_,0,SEEK_CUR); return n>=0 ? n : 0; }
#endif
  return volume_ == StorageVolume::Tf ? sd_.curPosition() : flash_.position();
}
uint64_t StorageFile::fileSize() const {
  Lock lock(storageMutex()); if (!valid()) return 0;
#ifndef FREEINK_HOST
  if (descriptor_ >= 0) { struct stat st{}; return !fstat(descriptor_,&st) ? st.st_size : 0; }
#endif
  return volume_ == StorageVolume::Tf ? sd_.fileSize() : flash_.size();
}
bool StorageFile::sync() {
  Lock lock(storageMutex()); if (!valid()) return false;
  if(!writeAllowed())return (flags_&O_ACCMODE)==O_RDONLY;
  if (volume_ == StorageVolume::Tf) return sd_.sync();
#ifdef FREEINK_HOST
  return flash_.sync();
#else
  return descriptor_ >= 0 && !fsync(descriptor_);
#endif
}
bool StorageFile::truncate(uint64_t size) {
  if(!writeAllowed())return false;
  Lock lock(storageMutex()); if (!valid() || (flags_ & O_ACCMODE) == O_RDONLY) return false;
  if (protectedWrite(use_) && size > allocated_) {
    uint32_t unit = cluster_;
    if (!unit) {
      uint64_t available;
      if (!VolumeStorage::instance().space(volume_, available, unit)) { writeError_ = EIO; return false; }
    }
    const auto occupied = roundClusters(allocated_, unit);
    if (size > occupied && !room(volume_, size - occupied, unit)) { writeError_ = errno; return false; }
    cluster_ = unit;
  }
  bool ok;
  if (volume_ == StorageVolume::Tf) ok = sd_.truncate(size);
#ifdef FREEINK_HOST
  else ok = flash_.truncate(size);
#else
  else ok = descriptor_ >= 0 && size <= INT32_MAX && !ftruncate(descriptor_,size);
#endif
  if (ok) allocated_ = size;
  return ok;
}
uint64_t StorageFile::modificationTime() const {
  Lock lock(storageMutex()); if (!valid()) return 0;
#ifdef FREEINK_HOST
  return volume_ == StorageVolume::Tf ? sd_.modificationTime() : flash_.modificationTime();
#else
  if (volume_ == StorageVolume::Tf) {
    uint16_t date=0,time=0;
    return sd_.getModifyDateTime(&date,&time) ? (uint64_t(date)<<16)|time : 0;
  }
  struct stat st{};
  return descriptor_ >= 0 && !fstat(descriptor_,&st) ? st.st_mtime : 0;
#endif
}
bool StorageFile::getName(char* out, size_t length) const {
  Lock lock(storageMutex()); if (!valid() || !out || !length) return false;
  if (volume_ == StorageVolume::Tf) return sd_.getName(out,length);
  const char* name = (descriptor_ >= 0 || directory_) ? path_.c_str() : flash_.name(); const char* base = name ? strrchr(name,'/') : nullptr;
  return snprintf(out,length,"%s",base ? base+1 : name ? name : "") < int(length);
}
int StorageFile::errorCode() const {
  Lock lock(storageMutex());if(!valid())return true;
  if(volume_==StorageVolume::Tf)return sd_.getError();
#ifdef FREEINK_HOST
  return flash_.iterationFailed();
#else
  return iterationError_;
#endif
}
StorageFile StorageFile::openNextFile() {
  Lock lock(storageMutex()); StorageFile next;
  if (!valid()) return next;
#ifndef FREEINK_HOST
  if(directory_) {
    errno=0;
    while(auto entry=readdir(static_cast<DIR*>(directory_))) {
      if(!strcmp(entry->d_name,".") || !strcmp(entry->d_name,".."))continue;
      auto path="/internal"+path_+(path_=="/"?"":"/")+entry->d_name;
      next=VolumeStorage::instance().open(path.c_str());if(!next)iterationError_=errno ? errno : EIO;else ++io[unsigned(volume_)].entries;return next;
    }
    if(errno)iterationError_=errno;return next;
  }
#endif
  if (volume_ == StorageVolume::Tf) next.sd_ = sd_.openNextFile(); else next.flash_ = flash_.openNextFile();
  next.adopt(volume_);if(next)++io[unsigned(volume_)].entries;return next;
}
}
