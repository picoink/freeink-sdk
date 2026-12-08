#include <TieredLayoutCache.h>
#include <HostMemory.h>
#include <HostRuntime.h>
#include <cassert>
#include <filesystem>
#include <unistd.h>

using namespace freeink;
namespace diskfs = std::filesystem;
int main(int argc, char** argv) {
  assert(argc == 3);
  const bool compact = atoi(argv[1]) == 8, tf = atoi(argv[2]) != 0;
  host::Json profile;
  assert(host::parseJson("{\"memory\":{\"ram_bytes\":524288,\"psram_bytes\":" +
                         std::to_string(atoi(argv[1])*1024*1024) + "}}", profile).empty());
  host::configureResources(profile);
  char root[] = "/tmp/freeink-tiered-XXXXXX";
  assert(mkdtemp(root));
  host::configureStorage(root);
  if (!tf) host::setDevice("faults",host::Json(host::Object{{"sd_mount",host::Json(true)}}));
  auto& disk = VolumeStorage::instance();
  assert(disk.begin());
  const auto volume = tf ? StorageVolume::Tf : StorageVolume::Internal;
  assert(disk.defaultVolume() == volume);
  const auto dir = std::string(disk.root(volume)) + "/.picoink/data/reader/cache/documents/book/version";
  TieredLayoutCache::enableReclamation();
  const char name[]="s0001-12345678.fibp";
  std::vector<uint8_t> data(545543), copy(data.size());
  for (size_t i=0;i<data.size();++i) data[i]=uint8_t((i>>11)^i);
  auto write = [&](TieredLayoutCache& cache, const char* key) {
    assert(cache.beginWrite(key));
    for(size_t at=0;at<data.size();) {
      const auto n=std::min<size_t>(3857,data.size()-at);
      assert(cache.write(data.data()+at,n));at+=n;
      uint8_t last;assert(cache.readBackAt(at-1,&last,1)==1 && last==data[at-1]);
    }
    assert(cache.endWrite());
  };
  {
    TieredLayoutCache cache;cache.setDir(dir.c_str());cache.pin(name);
    write(cache,name);
    assert(cache.readAt(name,0,copy.data(),copy.size())==int(copy.size()) && data==copy);
    auto io=storageIoStats(volume);
    assert(bool(io.written[unsigned(WriteUse::Layout)])==compact);
    assert(bool(io.written[unsigned(WriteUse::Pool)])==(compact && !tf));
    if (compact && !tf) {
      assert(disk.open("/internal/.picoink/layout-v1.pool").size()==2*1024*1024);
      for (unsigned i=2;i<=8;++i) {
        char next[32];snprintf(next,sizeof(next),"s%04u-12345678.fibp",i);write(cache,next);
      }
      assert(!cache.exists("s0002-12345678.fibp"));
    }
    assert(cache.beginWrite(name) && cache.write("bad",3));cache.abandonWrite();
    assert(cache.readAt(name,0,copy.data(),copy.size())==int(copy.size()) && data==copy);
    // Introduce a short write while replacing a good generation on disk.
    assert(cache.checkpoint(name));
    if (!compact) {
      assert(cache.beginWrite(name));
      assert(cache.write("new",3) && cache.endWrite());
      const auto fault = tf ? "sd_short_write" : "flash_short_write";
      host::setDevice("faults",host::Json(host::Object{{fault,host::Json(true)}}));
      assert(!cache.checkpoint(name));
      host::setDevice("faults",host::Json(host::Object{}));
      TieredLayoutCache recovered;
      recovered.setDir(dir.c_str());
      assert(recovered.readAt(name,0,copy.data(),copy.size())==int(copy.size()) && data==copy);
      write(cache,name);
      assert(cache.checkpoint(name));
    }
    auto checkpoint=storageIoStats(volume);
    assert(cache.checkpoint(name));
    assert(storageIoStats(volume).written[unsigned(WriteUse::Layout)]==checkpoint.written[unsigned(WriteUse::Layout)]);
  }
  {
    TieredLayoutCache cache;cache.setDir(dir.c_str());
    assert(cache.readAt(name,0,copy.data(),copy.size())==int(copy.size()) && data==copy);
  }
  if (compact && !tf) {
    // A chapter larger than the entire pool must complete on regular FAT.
    // Read across the migration boundary before publishing the new file.
    TieredLayoutCache big;
    const char key[] = "s0099-01234567.fibp";
    big.setDir(dir.c_str());
    assert(big.beginWrite(key));
    for (unsigned i=0; i<5; ++i) assert(big.write(data.data(), data.size()));
    assert(big.readBackAt(3*data.size(), copy.data(), data.size()) == int(data.size()) && copy == data);
    assert(big.endWrite());
    auto file = disk.open((dir + "/" + key).c_str());
    assert(file.size() == 5 * data.size());
    for (unsigned i=0; i<5; ++i)
      assert(file.read(copy.data(), data.size()) == int(data.size()) && copy == data);
  }
  // Recover the previous committed generation if power fails between renames.
  const auto real = diskfs::path(root)/(tf ? "tf" : "flash")/".picoink/data/reader/cache/documents/book/version"/name;
  diskfs::rename(real,real.string()+".old");
  {
    TieredLayoutCache recovered;recovered.setDir(dir.c_str());
    assert(recovered.readAt(name,0,copy.data(),copy.size())==int(copy.size()) && data==copy);
  }
  diskfs::rename(real.string()+".old",real);
  // Exact shared FAT floor, interleaved writers, an uncommitted replacement,
  // and reclaiming a verified cache before admitting another import.
  setenv("FREEINK_HOST_FLASH_CAPACITY","278528",1);
  if(!tf) diskfs::remove_all(diskfs::path(root)/"flash"/".picoink");
  auto a=disk.open("/internal/a",O_CREAT|O_RDWR,WriteUse::Import);
  auto b=disk.open("/internal/b",O_CREAT|O_RDWR,WriteUse::Cover);
  assert(a && b && a.write(data.data(),8192)==8192 && b.write(data.data(),8192)==8192);
  assert(!a.write("x",1) && a.writeError()==ENOSPC);
  assert(!b.write("x",1) && b.writeError()==ENOSPC);
  assert(!a.truncate(12288) && a.writeError()==ENOSPC && a.size()==8192);
  uint64_t available;uint32_t unit;
  assert(disk.space(StorageVolume::Internal,available,unit) && available==256*1024);
  auto db=disk.open("/internal/app.sqlite3",O_CREAT|O_RDWR,WriteUse::Database);
  assert(db && db.write(data.data(),4096)==4096);
  db.close();a.close();b.close();
  unsetenv("FREEINK_HOST_FLASH_CAPACITY");
  // A cache file with a Reader-generated name can fund an import; an
  // unrelated file in the same directory and authoritative data must survive.
  const std::string cacheDir="/internal/.picoink/data/reader/cache/documents/old/version";
  assert(disk.ensureDirectoryExists(cacheDir.c_str()));
  auto cold=disk.open((cacheDir+"/s0002-12345678.fibp").c_str(),O_CREAT|O_RDWR);
  assert(cold.write(data.data(),8192)==8192);cold.close();
  auto keep=disk.open((cacheDir+"/keep.txt").c_str(),O_CREAT|O_RDWR);
  assert(keep.write("x",1)==1);keep.close();
  // With the floor already reached, recover one cold file for this append.
  uint64_t occupied=0;
  for(const auto& child:diskfs::recursive_directory_iterator(diskfs::path(root)/"flash"))
    occupied+=child.is_directory()?4096:((child.file_size()+4095)/4096)*4096;
  setenv("FREEINK_HOST_FLASH_CAPACITY",std::to_string(occupied+256*1024).c_str(),1);
  auto incoming=disk.open("/internal/a",O_APPEND|O_RDWR,WriteUse::Import);
  assert(incoming.write(data.data(),4096)==4096);incoming.close();
  assert(!disk.exists((cacheDir+"/s0002-12345678.fibp").c_str()) &&
         disk.exists((cacheDir+"/keep.txt").c_str()) && disk.exists("/internal/app.sqlite3"));
  unsetenv("FREEINK_HOST_FLASH_CAPACITY");
  diskfs::remove_all(root);
}
