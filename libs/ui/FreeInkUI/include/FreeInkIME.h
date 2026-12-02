#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace freeink::ime {
constexpr unsigned MaxKeys = 32, MaxChoices = 12;
enum class Change { Pass, Composing, Candidates, Commit, Cancel };
struct Choice { std::string word, reading; int score; };
struct Frequency { std::string word; unsigned uses; };
using Learning = std::vector<Frequency>;
struct Result { Change change; std::string text; };

class Dictionary {
 public:
  Dictionary();
  // Bytes are borrowed until reset(). Invalid replacements leave the old table intact.
  bool attach(const uint8_t* data, size_t size);
  void reset();
  struct Entry { std::string_view key, simple, trad; unsigned weight; };
  template<class Callback> void visit(unsigned first, Callback callback) const {
    if (first >= 27) return;
    for (auto p = buckets_[first]; p < buckets_[first+1];) {
      unsigned k=p[0], s=p[1], t=p[2], weight=p[3];
      auto bytes=reinterpret_cast<const char*>(p+4);
      callback(Entry{{bytes,k},{bytes+k,s},{t?bytes+k+s:bytes+k,t?t:s},weight});
      p+=4+k+s+t;
    }
  }
 private:
  std::array<const uint8_t*,28> buckets_{};
};

class Session {
 public:
  void begin(bool password=false);
  Result toggle();
  Result toggleTraditional(const Dictionary&, const Learning&);
  Result toggleParts(const Dictionary&, const Learning&);
  Result type(std::string_view letters, const Dictionary&, const Learning&);
  Result choose(unsigned index, const Dictionary&, Learning&);
  Result backspace(const Dictionary&, const Learning&);
  Result cancel();
  void filterReading(std::string reading, const Dictionary&, const Learning&);
  const std::vector<Choice>& choices() const { return choices_; }
  const std::string& spelling() const { return spelling_; }
  bool chinese() const {return chinese_;}
  bool traditional() const {return traditional_;}
  bool parts() const {return parts_;}
  bool password() const {return password_;}
 private:
  void clear();
  void evaluate(const Dictionary&,const Learning&);
  std::vector<uint32_t> keys_;
  std::vector<std::string> labels_;
  std::string spelling_, filter_;
  std::vector<Choice> choices_;
  bool chinese_=true, traditional_=false, password_=false, parts_=false;
};
}
