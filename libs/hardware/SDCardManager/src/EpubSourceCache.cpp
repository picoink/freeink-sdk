#include "EpubSourceCache.h"
#if FREEINK_TIERED_LAYOUT
#include <algorithm>
#include <new>

namespace freeink {
namespace {
using Catalog = book::BookCatalog;
using namespace resources;
void* allocate(size_t bytes) {
  return Memory::get().allocate(bytes, Category::BookSource, currentOwner, Lifetime::Cache, CacheUse::File);
}
int readFile(StorageFile& file, uint64_t offset, void* out, uint32_t n) {
  return file.seekSet(offset) ? file.read(out, n) : -1;
}
}  // namespace

// A large markup member can be genuine prose or an inline base64 asset. Scan
// its inflated stream in idle slices before admitting its compressed bytes.
struct EpubSourceCache::MarkupProbe : book::BookSource {
  Entry* entry = nullptr;
  StorageFile* file = nullptr;
  uint32_t readBytes = 0;
  unsigned matched = 0;
  book::ZipEntry zip{};
  book::ZipEntryReader reader;
  alignas(16) uint8_t scratch[56 * 1024];
  int32_t readAt(uint64_t at, void* dst, uint32_t n) override {
    if (readBytes + n > 16 * 1024) return -1;
    const int got = readFile(*file, at, dst, n);
    if (got > 0) readBytes += got;
    return got;
  }
  uint64_t size() const override { return file->size(); }
};
void EpubSourceCache::stopProbe() {
  if (probe_) {
    probe_->~MarkupProbe();
    resources::release(probe_);
    probe_ = nullptr;
  }
}
bool EpubSourceCache::inspectLarge(StorageFile& file, Entry& e) {
  if (probe_ && probe_->entry != &e) return false;
  if (!probe_) {
    auto* raw = allocate(sizeof(MarkupProbe));
    if (!raw) return false;
    probe_ = new (raw) MarkupProbe;
    probe_->entry = &e;
    probe_->file = &file;
    auto& zip = probe_->zip;
    zip.localHeaderOffset = e.zip.header;
    zip.compressedSize = e.zip.compressed;
    zip.uncompressedSize = e.zip.expanded;
    zip.method = e.zip.method;
    book::Arena arena;
    arena.init(probe_->scratch, sizeof(probe_->scratch));
    if (probe_->reader.open(*probe_, zip, arena) != book::BookStatus::Ok) {
      stopProbe();
      return false;
    }
  }
  probe_->file = &file;
  uint8_t chunk[1024];
  constexpr char marker[] = "data:image/";
  const int n = probe_->reader.read(chunk, sizeof(chunk));
  stats_.inspected += probe_->readBytes;
  probe_->readBytes = 0;
  for (int i = 0; i < n; ++i) {
    const auto c = chunk[i] >= 'A' && chunk[i] <= 'Z' ? chunk[i] + 32 : chunk[i];
    probe_->matched = c == marker[probe_->matched] ? probe_->matched + 1 : unsigned(c == 'd');
    if (probe_->matched == sizeof(marker) - 1) {
      e.large = Entry::Inline;
      break;
    }
  }
  if (!n && probe_->reader.totalProduced() == e.zip.expanded) e.large = Entry::TextOnly;
  if (n <= 0 || e.large != Entry::Unknown) {
    stopProbe();
    return n >= 0;
  }
  return true;
}

void EpubSourceCache::drop(Entry& e) {
  if (!e.bytes) return;
  resources::release(e.bytes);
  stats_.unused += e.speculative;
  stats_.outstanding -= e.speculative;
  e.bytes = nullptr;
  e.speculative = e.filled = e.lastUse = 0;
}
void EpubSourceCache::trim() {
  stopProbe();
  for (size_t i = 0; i < count_; ++i) drop(index_[i]);
  exhausted_ = true;
}
void EpubSourceCache::clear() {
  trim();
  resources::release(index_);
  index_ = nullptr;
  count_ = cursor_ = 0;
  current_ = UINT32_MAX;
  identity_[0] = 0;
}
bool EpubSourceCache::attach(const Catalog& catalog, const char* identity) {
  if (index_ && fingerprint_ == catalog.fingerprint() && !strcmp(identity_, identity)) return true;
  clear();
  if (strlen(identity) >= sizeof(identity_)) return false;
  size_t n = catalog.sourceCount();
  if (!n || n > SIZE_MAX / sizeof(Entry)) return false;
  index_ = static_cast<Entry*>(allocate(n * sizeof(Entry)));
  if (!index_) return false;
  Catalog::SourceEntry block[16];
  for (size_t i = 0; i < n;) {
    const auto take = std::min(n - i, std::size(block));
    if (!catalog.sourceEntries(i, block, take)) {
      clear();
      return false;
    }
    for (size_t j = 0; j < take; ++j, ++i) {
      new (&index_[i]) Entry{};
      index_[i].zip = block[j];
    }
  }
  count_ = n;
  std::sort(index_, index_ + n, [](const Entry& a, const Entry& b) { return a.zip.header < b.zip.header; });
  memcpy(identity_, identity, strlen(identity) + 1);
  fingerprint_ = catalog.fingerprint();
  exhausted_ = false;
  return true;
}
EpubSourceCache::Entry* EpubSourceCache::lookup(uint64_t offset) const {
  if (!count_) return nullptr;
  auto it = std::upper_bound(index_, index_ + count_, offset,
                             [](uint64_t key, const Entry& e) { return key < e.zip.header; });
  return it == index_ ? nullptr : it - 1;
}
bool EpubSourceCache::header(StorageFile& file, Entry& e) {
  if (e.data) return true;
  auto* h = e.header;
  if (readFile(file, e.zip.header, h, 30) != 30 || memcmp(h, "PK\x03\x04", 4)) return false;
  const uint64_t offset =
      uint64_t(e.zip.header) + 30u + h[26] + (uint32_t(h[27]) << 8) + h[28] + (uint32_t(h[29]) << 8);
  const uint64_t end = &e + 1 < index_ + count_ ? (&e + 1)->zip.header : file.size();
  if (offset > end || e.zip.compressed > end - offset || (h[8] | (h[9] << 8)) != e.zip.method) return false;
  e.data = offset;
  return true;
}
bool EpubSourceCache::admit(Entry& e, bool foreground) {
  if (e.bytes) return true;
  // Large entries remain streaming until the idle check has identified prose.
  if (e.zip.kind != Catalog::Text || !e.zip.compressed ||
      (e.zip.expanded > 512 * 1024 && e.large != Entry::TextOnly) || (e.zip.method != 0 && e.zip.method != 8))
    return false;
  auto& memory = resources::Memory::get();
  const size_t cap = resources::compactExternalMemory() ? 512 * 1024 : 2 * 1024 * 1024;
  if (e.zip.compressed >= cap || count_ * sizeof(Entry) > cap - e.zip.compressed) return false;
  while (foreground &&
         memory.cacheRoom(resources::Category::BookSource, resources::CacheUse::File) < e.zip.compressed) {
    Entry* victim = nullptr;
    for (size_t i = 0; i < count_; ++i) {
      auto& candidate = index_[i];
      if (candidate.bytes && candidate.zip.header != current_ &&
          (!victim || candidate.lastUse < victim->lastUse))
        victim = &candidate;
    }
    if (!victim) break;
    drop(*victim);
  }
  e.bytes = static_cast<uint8_t*>(allocate(e.zip.compressed));
  return e.bytes != nullptr;
}
int EpubSourceCache::read(StorageFile& file, uint64_t at, void* out, uint32_t len) {
  auto* e = lookup(at);
  if (!e) return readFile(file, at, out, len);
  if (at == e->zip.header && len == sizeof(e->header)) {
    if (!header(file, *e)) return -1;
    memcpy(out, e->header, len);
    return len;
  }
  if (!e->data || at < e->data || at - e->data > e->zip.compressed ||
      len > e->zip.compressed - (at - e->data))
    return readFile(file, at, out, len);
  const uint32_t pos = at - e->data;
  uint8_t* dst = static_cast<uint8_t*>(out);
  uint32_t hit = 0;
  if (e->bytes && pos < e->filled) {
    hit = std::min(len, e->filled - pos);
    memcpy(dst, e->bytes + pos, hit);
    stats_.hit += hit;
    // Warmed bytes form a suffix of the valid prefix.
    const uint32_t start = e->filled - e->speculative;
    if (pos <= start && pos + hit > start) {
      e->speculative -= pos + hit - start;
      stats_.outstanding -= pos + hit - start;
    }
    e->lastUse = ++clock_;
    if (hit == len) return len;
  }
  const int n = readFile(file, at + hit, dst + hit, len - hit);
  if (n <= 0) return hit ? int(hit) : n;
  switch (e->zip.kind) {
    case Catalog::Text:
      stats_.textRead += n;
      if (pos + hit == e->filled && admit(*e, true)) {
        memcpy(e->bytes + e->filled, dst + hit, n);
        e->filled += n;
        e->lastUse = ++clock_;
      }
      break;
    case Catalog::Image:
      stats_.imageRead += n;
      break;
    case Catalog::Font:
      stats_.fontRead += n;
      break;
  }
  return int(hit) + n;
}
void EpubSourceCache::warm(StorageFile& file, uint32_t current, uint32_t next, bool wholeBook) {
  if (!index_ || (exhausted_ && current == current_) || !file) return;
  if (current != current_) {
    stopProbe();
    current_ = current;
    cursor_ = 0;
    exhausted_ = false;
  }
  if (exhausted_) return;
  auto fill = [&](Entry* e) {
    if (!e || e->filled == e->zip.compressed || e->zip.kind != Catalog::Text) return false;
    if (e->zip.expanded > 512 * 1024 && e->large == Entry::Unknown) {
      const size_t cap = resources::compactExternalMemory() ? 512 * 1024 : 2 * 1024 * 1024;
      if (e->zip.compressed >= cap - count_ * sizeof(Entry)) return false;
      return inspectLarge(file, *e);
    }
    if (!admit(*e, false)) return false;
    if (!header(file, *e)) {
      drop(*e);
      return false;
    }
    auto want = std::min<uint32_t>(16 * 1024, e->zip.compressed - e->filled);
    int got = readFile(file, e->data + e->filled, e->bytes + e->filled, want);
    if (got <= 0) {
      drop(*e);
      return false;
    }
    e->filled += got;
    e->speculative += got;
    stats_.warmed += got;
    stats_.outstanding += got;
    return true;
  };
  if (!wholeBook && probe_ && probe_->entry->zip.header!=current && probe_->entry->zip.header!=next) stopProbe();
  for (auto key : {current, next}) {
    auto e = lookup(key);
    if (e && e->zip.header == key && fill(e)) return;
  }
  if (!wholeBook) return;
  // Even books with thousands of uncacheable resources yield between slices.
  for (unsigned i = 0; i < 16 && cursor_ < count_; ++i) {
    if (fill(&index_[cursor_])) return;
    ++cursor_;
  }
  exhausted_ = cursor_ == count_;
}
bool EpubSourceCache::dimensions(uint32_t key, book::ImageInfo& info) const {
  auto e = lookup(key);
  if (!e || e->zip.header != key || !e->image.width) return false;
  info = e->image;
  return true;
}
void EpubSourceCache::remember(uint32_t key, const book::ImageInfo& info) {
  auto e = lookup(key);
  if (e && e->zip.header == key) e->image = info;
}
}  // namespace freeink
#endif
