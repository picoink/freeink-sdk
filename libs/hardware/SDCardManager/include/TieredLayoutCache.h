#pragma once

#include <BoardConfig.h>
#if defined(FREEINK_HOST) || FREEINK_DEVICE_PICOINK_PRO || FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_READ_PICO
#define FREEINK_TIERED_LAYOUT 1
#include <BookStorage.h>
#include <StorageReadWindow.h>
#include <list>
#include <vector>

namespace freeink {
// Single content-worker owner. Each published generation remains immutable
// while the engine builds or reads the next generation.
class TieredLayoutCache final : public book::CacheStorage {
 public:
  TieredLayoutCache();
  static void enableReclamation();
  ~TieredLayoutCache() override;
  void setDir(const char*);
  void pin(const char* chapter);
  void protectPrevious(const char* chapter);
  void trim();
  bool checkpoint(const char*);
  void onPressure(bool (*reclaim)(void*), void* context) { reclaim_ = reclaim; context_ = context; }
  int error() const { return error_; }
  void clearError() { error_ = 0; }

  bool exists(const char*) override;
  bool remove(const char*) override;
  int64_t fileSize(const char*) override;
  int32_t readAt(const char*, uint32_t, void*, uint32_t) override;
  bool beginWrite(const char*) override;
  bool write(const void*, uint32_t) override;
  bool endWrite() override;
  void abandonWrite();
  int32_t readBackAt(uint32_t, void*, uint32_t) override;

 private:
  static constexpr size_t blockSize = 16 * 1024;
  struct Entry {
    std::string name;
    uint32_t size = 0;
    bool durable = false;
    std::vector<resources::Buffer<uint8_t>> ram;
    std::vector<unsigned> slots;
    ~Entry();
  };
  static bool reclaimOne(StorageVolume);
  static TieredLayoutCache* instances_;
  TieredLayoutCache* next_ = nullptr;
  std::string directory_, current_, previous_, writing_, temporary_;
  std::list<Entry> entries_, staging_;
  StorageFile writer_, pool_;
  struct Window { std::string name; StorageReadWindow file; };
  Window windows_[2];
  bool (*reclaim_)(void*) = nullptr;
  void* context_ = nullptr;
  unsigned replace_ = 0;
  int error_ = 0;
  Entry* find(const char*);
  void invalidate();
  bool evict(bool pooled);
  bool openPool();
  bool appendPool(Entry&, uint32_t, const uint8_t*, size_t);
  bool spill(Entry&);
  bool startFile(const std::string&);
  bool publish(const std::string&);
  bool copyVerified(Entry&, StorageFile&, bool toPool);
  bool fail(int reason);
  int readEntry(const Entry&, uint32_t, void*, uint32_t);
  StorageReadWindow* reader(const char*);
};
}
#else
#define FREEINK_TIERED_LAYOUT 0
#endif
