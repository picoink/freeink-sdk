#include <TieredLayoutCache.h>
#if FREEINK_TIERED_LAYOUT
#include <algorithm>
#include <array>
#include <bitset>
#include <cerrno>
#include <cstring>

namespace freeink {
namespace {
constexpr char poolPath[] = "/internal/.picoink/layout-v1.pool";
constexpr size_t poolBytes = 2 * 1024 * 1024;
constexpr size_t slotBytes = 16 * 1024;
// The first slot identifies the file. Entries are session scratch; sleep
// checkpoints have their own versioned book paths and survive a reset.
std::bitset<poolBytes / slotBytes> occupied;
constexpr char magic[] = "FreeInk layout scratch v1";
auto& disk() { return VolumeStorage::instance(); }
}
TieredLayoutCache* TieredLayoutCache::instances_ = nullptr;
void TieredLayoutCache::enableReclamation() { disk().setCacheReclaimer(reclaimOne); }
TieredLayoutCache::TieredLayoutCache() {
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  next_ = instances_;
  instances_ = this;
}
void TieredLayoutCache::pin(const char* chapter) {
  std::lock_guard<std::recursive_mutex> lock(storageMutex()); current_ = chapter;
}
void TieredLayoutCache::protectPrevious(const char* chapter) {
  std::lock_guard<std::recursive_mutex> lock(storageMutex()); previous_ = chapter;
}
// Only exact Reader-generated names in its private cache tree are disposable.
// Bound traversal by the directory format; leave all other app and user files alone.
bool TieredLayoutCache::reclaimOne(StorageVolume volume) {
  const std::string root = std::string(VolumeStorage::root(volume)) + "/.picoink/data/reader/cache/";
  std::string candidate;
  uint64_t oldest = UINT64_MAX;
  auto visit = [&](auto&& self, const std::string& path, unsigned remaining, bool cover) -> void {
    auto dir = disk().open(path.c_str());
    if (!dir || !dir.isDirectory()) return;
    for (auto child = dir.openNextFile(); child; child = dir.openNextFile()) {
      char name[120]{};
      if (!child.getName(name, sizeof(name))) continue;
      auto full = path + "/" + name;
      if (child.isDirectory()) {
        child.close();
        if (remaining) self(self, full, remaining-1, cover);
        continue;
      }
      if (remaining) continue;
      unsigned spine, hash; int end = 0;
      if (cover) {
        const std::string filename(name);
        const std::string suffix = "-160x240-q90-v1.jpg";
        auto at = filename.find(suffix);
        if (!at || at == std::string::npos || filename.substr(0,at).find_first_not_of("0123456789abcdef-v") != std::string::npos ||
            (filename.substr(at) != suffix && filename.substr(at) != suffix + ".g4")) continue;
      } else if (strcmp(name, "catalog.fibc") &&
                 (sscanf(name, "s%5u-%8x.fibp%n", &spine, &hash, &end) != 2 || !end || name[end])) continue;
      bool pinned = false;
      for (auto cache = instances_; cache; cache = cache->next_)
        if (cache->directory_ == path &&
            (!strcmp(name,"catalog.fibc") || cache->current_ == name || cache->previous_ == name || cache->writing_ == name)) pinned = true;
      const auto age = child.modificationTime();
      if (!pinned && age <= oldest) { oldest = age; candidate = full; }
    }
  };
  visit(visit, root + "covers", 0, true);
  visit(visit, root + "documents", 2, false);
  return !candidate.empty() && disk().remove(candidate.c_str());
}
TieredLayoutCache::Entry::~Entry() {
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  for (auto slot : slots) occupied.reset(slot);
}
TieredLayoutCache::~TieredLayoutCache() {
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  abandonWrite();
  auto p = &instances_;
  while (*p != this) p = &(*p)->next_;
  *p = next_;
}
void TieredLayoutCache::invalidate() {
  for (auto& window : windows_) { window.file.close(); window.name.clear(); }
}
void TieredLayoutCache::setDir(const char* dir) {
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  abandonWrite();
  invalidate();
  if (directory_ != dir) entries_.clear();
  pool_.close();
  directory_ = dir;
  current_.clear();
  previous_.clear();
  clearError();
}
TieredLayoutCache::Entry* TieredLayoutCache::find(const char* name) {
  for (auto it = entries_.begin(); it != entries_.end(); ++it) {
    if (it->name != name) continue;
    entries_.splice(entries_.begin(), entries_, it);
    return &entries_.front();
  }
  return nullptr;
}
bool TieredLayoutCache::evict(bool pooled) {
  for (auto it = entries_.end(); it != entries_.begin();) {
    --it;
    if (it->name == "catalog.fibc" || it->name == current_ || it->name == previous_ ||
        (!staging_.empty() && it->name == staging_.front().name)) continue;
    if (pooled ? it->slots.empty() : it->ram.empty()) continue;
    entries_.erase(it);
    return true;
  }
  return false;
}
void TieredLayoutCache::trim() { while (evict(false)) {} }
bool TieredLayoutCache::fail(int reason) {
  error_ = reason ? reason : EIO;
  return false;
}
StorageReadWindow* TieredLayoutCache::reader(const char* name) {
  for (auto& window : windows_) if (window.name == name && window.file) return &window.file;
  auto& window = windows_[replace_++ % 2];
  const auto path = directory_ + "/" + name;
  if (!window.file.open(path.c_str()) && !window.file.open((path + ".old").c_str())) return nullptr;
  window.name = name;
  return &window.file;
}
bool TieredLayoutCache::exists(const char* name) { return find(name) || reader(name); }
bool TieredLayoutCache::remove(const char* name) {
  invalidate();
  if (find(name)) entries_.pop_front();
  const auto path = directory_ + "/" + name;
  disk().remove((path + ".old").c_str());
  return !disk().exists(path.c_str()) || disk().remove(path.c_str());
}
int64_t TieredLayoutCache::fileSize(const char* name) {
  if (auto entry = find(name)) return entry->size;
  auto file = reader(name);
  return file ? int64_t(file->size()) : -1;
}
int TieredLayoutCache::readEntry(const Entry& entry, uint32_t offset, void* dst, uint32_t length) {
  if (offset >= entry.size) return 0;
  const auto count = std::min(length, entry.size - offset);
  auto out = static_cast<uint8_t*>(dst);
  for (uint32_t done = 0; done < count;) {
    const size_t block = offset / blockSize, within = offset % blockSize;
    const size_t part = std::min<size_t>(count - done, blockSize - within);
    if (!entry.ram.empty()) memcpy(out + done, entry.ram[block].get() + within, part);
    else if (!pool_.seekSet(entry.slots[block] * blockSize + within) || pool_.read(out + done, part) != int(part)) {
      fail(EIO); return -1;
    }
    offset += part; done += part;
  }
  return count;
}
int32_t TieredLayoutCache::readAt(const char* name, uint32_t offset, void* dst, uint32_t length) {
  if (auto entry = find(name)) return readEntry(*entry, offset, dst, length);
  auto file = reader(name);
  const int result = file ? file->readAt(offset, dst, length) : -1;
  if (result < 0 || (!result && length && offset < file->size())) { fail(EIO); return -1; }
  return result;
}
bool TieredLayoutCache::beginWrite(const char* name) {
  abandonWrite();
  clearError();
  staging_.emplace_front();
  staging_.front().name = name;
  std::lock_guard<std::recursive_mutex> lock(storageMutex()); writing_ = name;
  return true;
}
void TieredLayoutCache::abandonWrite() {
  writer_.close();
  if (!temporary_.empty()) disk().remove(temporary_.c_str());
  temporary_.clear();
  staging_.clear();
  std::lock_guard<std::recursive_mutex> lock(storageMutex()); writing_.clear();
}
bool TieredLayoutCache::openPool() {
  if (pool_) return true;
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  auto& fs = disk();
  if (!fs.exists(poolPath)) {
    if (!fs.ensureDirectoryExists("/internal/.picoink", WriteUse::Pool)) return false;
    const std::string temp = std::string(poolPath) + ".tmp";
    if (fs.exists(temp.c_str()) && !fs.remove(temp.c_str())) return false;
    uint64_t available; uint32_t unit;
    if (!fs.space(StorageVolume::Internal, available, unit) || available < poolBytes + 256*1024 + unit) return false;
    auto file = fs.open(temp.c_str(), O_RDWR | O_CREAT | O_TRUNC, WriteUse::Pool);
    static const uint8_t zeros[1024]{};
    bool ok = bool(file);
    for (size_t pos = 0; ok && pos < poolBytes; pos += sizeof(zeros))
      ok = file.write(zeros, sizeof(zeros)) == sizeof(zeros);
    char check[sizeof(magic)];
    ok = ok && file.seekSet(0) && file.write(magic, sizeof(magic)) == sizeof(magic) && file.sync() &&
         file.size() == poolBytes && file.seekSet(0) && file.read(check, sizeof(check)) == sizeof(check) &&
         !memcmp(check, magic, sizeof(magic)) && file.seekSet(poolBytes - 1) && file.read() == 0;
    file.close();
    if (!ok || !fs.rename(temp.c_str(), poolPath)) { fs.remove(temp.c_str()); return false; }
  }
  pool_ = fs.open(poolPath, O_RDWR, WriteUse::Layout);
  char header[sizeof(magic)];
  if (!pool_ || pool_.size() != poolBytes || pool_.read(header, sizeof(header)) != sizeof(header) ||
      memcmp(header, magic, sizeof(header))) { pool_.close(); return false; }
  return true;
}
bool TieredLayoutCache::appendPool(Entry& entry, uint32_t offset, const uint8_t* src, size_t size) {
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  while (size) {
    const size_t block = offset / blockSize, within = offset % blockSize;
    if (block == entry.slots.size()) {
      size_t slot = 1;
      while (slot < occupied.size() && occupied.test(slot)) ++slot;
      if (slot == occupied.size()) {
        if (evict(true)) continue;
        return fail(ENOSPC);
      }
      entry.slots.push_back(slot);
      occupied.set(slot);
    }
    const auto part = std::min(size, blockSize - within);
    if (!pool_.seekSet(entry.slots[block] * blockSize + within) || pool_.write(src, part) != part)
      return fail(pool_.writeError());
    src += part; offset += part; size -= part;
  }
  return true;
}
bool TieredLayoutCache::startFile(const std::string& path) {
  if (!disk().ensureDirectoryExists(directory_.c_str(), WriteUse::Layout)) return fail(errno);
  char suffix[32];
  snprintf(suffix, sizeof(suffix), ".%zx.tmp", reinterpret_cast<size_t>(this));
  temporary_ = path + suffix;
  writer_ = disk().open(temporary_.c_str(), O_RDWR | O_CREAT | O_TRUNC, WriteUse::Layout);
  return writer_ || fail(writer_.writeError());
}
// Copy a bounded piece at a time. Keep the source until the entire destination
// is synced and its bytes verified. This also works for a partially built chapter.
bool TieredLayoutCache::copyVerified(Entry& entry, StorageFile& file, bool toPool) {
  uint8_t buf[512], check[sizeof(buf)];
  for (uint32_t at = 0; at < entry.size;) {
    const auto n = std::min<size_t>(sizeof(buf), entry.size - at);
    if (readEntry(entry, at, buf, n) != int(n)) return fail(EIO);
    if (toPool) {
      if (!appendPool(entry, at, buf, n)) return false;
    } else if (file.write(buf, n) != n) return fail(file.writeError());
    at += n;
  }
  if (!file.sync()) return fail(EIO);
  for (uint32_t at = 0; at < entry.size;) {
    const auto n = std::min<size_t>(sizeof(buf), entry.size - at);
    const auto dest = toPool ? entry.slots[at / blockSize] * blockSize + at % blockSize : at;
    if (readEntry(entry, at, buf, n) != int(n) || !file.seekSet(dest) ||
        file.read(check, n) != int(n) || memcmp(check, buf, n)) return fail(EIO);
    at += n;
  }
  return true;
}
bool TieredLayoutCache::spill(Entry& entry) {
  if (resources::compactExternalMemory() && disk().defaultVolume() == StorageVolume::Internal &&
      entry.slots.empty() && openPool() && copyVerified(entry, pool_, true)) {
    entry.ram.clear(); return true;
  }
  if (!startFile(directory_ + "/" + entry.name) || !copyVerified(entry, writer_, false)) return false;
  entry.ram.clear();
  clearError();
  return true;
}
bool TieredLayoutCache::write(const void* data, uint32_t length) {
  if (staging_.empty() || error_) return false;
  auto& entry = staging_.front();
  if (length > UINT32_MAX - entry.size) return fail(EFBIG);
  auto src = static_cast<const uint8_t*>(data);
  while (length) {
    if (writer_) {
      if (writer_.write(src, length) != length) return fail(writer_.writeError());
      entry.size += length; return true;
    }
    if (!entry.slots.empty()) {
      if (appendPool(entry, entry.size, src, length)) { entry.size += length; return true; }
      if (error_ != ENOSPC || !spill(entry)) return false;
      continue;
    }
    size_t within = entry.size % blockSize;
    if (!within) {
      void* bytes;
      do {
        bytes = resources::Memory::get().allocate(blockSize, resources::Category::LayoutCache, 0,
                                                  resources::Lifetime::Cache);
      } while (!bytes && (evict(false) || (reclaim_ && reclaim_(context_))));
      if (!bytes) {
        if (!spill(entry)) return false;
        // An empty source has no slots yet.
        if (!writer_ && entry.size == 0) {
          if (!appendPool(entry, 0, src, std::min<size_t>(blockSize, length))) {
            if (!startFile(directory_ + "/" + entry.name)) return false;
            clearError(); continue;
          }
          const auto part = std::min<size_t>(blockSize, length);
          entry.size += part; length -= part; src += part;
        }
        continue;
      }
      entry.ram.emplace_back(static_cast<uint8_t*>(bytes), &resources::release);
    }
    auto part = std::min<size_t>(length, blockSize - within);
    memcpy(entry.ram.back().get() + within, src, part);
    entry.size += part; length -= part; src += part;
  }
  return true;
}
int32_t TieredLayoutCache::readBackAt(uint32_t offset, void* dst, uint32_t length) {
  if (staging_.empty()) return -1;
  auto& entry = staging_.front();
  if (!writer_) return readEntry(entry, offset, dst, length);
  if (!writer_.seekSet(offset)) return -1;
  const int result = writer_.read(dst, length);
  return writer_.seekSet(entry.size) ? result : -1;
}
bool TieredLayoutCache::publish(const std::string& path) {
  if (!writer_.sync()) return fail(EIO);
  writer_.close();
  invalidate();
  const auto old = path + ".old";
  if (disk().exists(path.c_str())) {
    if (disk().exists(old.c_str()) && !disk().remove(old.c_str())) return fail(EIO);
    if (!disk().rename(path.c_str(), old.c_str())) return fail(EIO);
  }
  if (!disk().rename(temporary_.c_str(), path.c_str())) return fail(EIO);
  temporary_.clear();
  disk().remove(old.c_str());
  return true;
}
bool TieredLayoutCache::endWrite() {
  if (staging_.empty() || error_) return false;
  auto& entry = staging_.front();
  const bool onDisk = bool(writer_);
  if (onDisk && !publish(directory_ + "/" + entry.name)) return false;
  if (!onDisk && !entry.slots.empty() && !pool_.sync()) return fail(EIO);
  if (find(entry.name.c_str())) entries_.pop_front();
  std::lock_guard<std::recursive_mutex> lock(storageMutex());
  writing_.clear();
  if (onDisk) staging_.clear();
  else entries_.splice(entries_.begin(), staging_, staging_.begin());
  return true;
}
bool TieredLayoutCache::checkpoint(const char* name) {
  if (!staging_.empty()) return false;
  auto entry = find(name);
  if (!entry || entry->durable) return true;
  const auto path = directory_ + "/" + name;
  if (!startFile(path) || !copyVerified(*entry, writer_, false) || !publish(path)) {
    abandonWrite(); return false;
  }
  entry->durable = true;
  return true;
}
}
#endif
