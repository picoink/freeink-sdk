#pragma once
#include <TieredLayoutCache.h>
#if FREEINK_TIERED_LAYOUT
#include <BookCatalog.h>
#include <epub/ImageProbe.h>

namespace freeink {
class ReadingCadence {
 public:
  void reset(uint32_t now) { since_=now; turns_=0; direction_=0; }
  void turn(uint32_t now,int direction) {
    if (direction_ && direction_!=direction) reset(now);
    direction_=direction;
    if (turns_<3) ++turns_;
  }
  bool wholeBook(uint32_t now) const { return turns_>=3 && uint32_t(now-since_)>=30000; }
 private:
  uint32_t since_=0;
  unsigned turns_=0;
  int direction_=0;
};

// One serial content worker owns this index. File offsets, never pointers into
// a layout arena, identify the original compressed bytes across a reflow.
class EpubSourceCache {
 public:
  struct Stats {
    uint64_t textRead = 0, imageRead = 0, fontRead = 0, hit = 0, warmed = 0, unused = 0, outstanding = 0,
             inspected = 0;
    bool wholeBook = false;
  };
  EpubSourceCache() = default;
  EpubSourceCache(const EpubSourceCache&) = delete;
  EpubSourceCache& operator=(const EpubSourceCache&) = delete;
  ~EpubSourceCache() { clear(); }
  bool attach(const book::BookCatalog&, const char* identity);
  void preloadBook(StorageFile&, book::BookSource&, book::Arena&);
  void preloadChapter(StorageFile&, book::BookSource&, const book::ZipCatalog&,
                      const book::ZipEntry&, const char* href, book::Arena&);
  bool residentIcon(uint32_t header) const;
  int read(StorageFile&, uint64_t offset, void* dst, uint32_t length);
  bool dimensions(uint32_t header, book::ImageInfo&) const;
  void remember(uint32_t header, const book::ImageInfo&);
  void warm(StorageFile&, uint32_t current, uint32_t next, bool wholeBook=true);
  void trim();
  void clear();
  const Stats& stats() const { return stats_; }

 private:
  struct Entry {
    book::BookCatalog::SourceEntry zip;
    uint64_t data;
    uint8_t* bytes;
    uint32_t filled, lastUse, speculative;
    uint8_t header[30];
    enum { Unknown, TextOnly, Inline } large;
    book::ImageInfo image;
    bool wanted = false;  // referenced by the chapter being prepared
    bool iconCandidate() const;
    bool smallIcon() const;
  };
  struct MarkupProbe;
  MarkupProbe* probe_ = nullptr;
  bool inspectLarge(StorageFile&, Entry&);
  void stopProbe();
  Entry* index_ = nullptr;
  size_t count_ = 0, cursor_ = 0;
  uint32_t fingerprint_ = 0, current_ = UINT32_MAX, clock_ = 0;
  char identity_[256]{};
  bool exhausted_ = false;
  Stats stats_;
  Entry* lookup(uint64_t offset) const;
  void drop(Entry&);
  bool managed_ = false;
  bool fillEntry(StorageFile&, book::BookSource&, Entry&);
  bool identifyIcon(book::BookSource&, book::Arena&, Entry&);
  bool admit(Entry&, bool foreground);
  bool header(StorageFile&, Entry&);
};
}  // namespace freeink
#endif
