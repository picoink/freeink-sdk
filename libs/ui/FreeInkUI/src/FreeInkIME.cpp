#include "../include/FreeInkIME.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace freeink::ime {
namespace {
#include "BasicDictionary.inc"
uint32_t little(const uint8_t* p) {
  return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
uint32_t crc32(const uint8_t* p,size_t n) {
  uint32_t crc=~0u;
  while(n--){crc^=*p++;for(int b=0;b<8;++b)crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));}
  return ~crc;
}
unsigned bucket(char c) {return c=='~'?26:unsigned(c-'a');}
void offer(std::vector<Choice>& choices,std::string_view word,std::string_view reading,int score) {
  if(choices.size()==MaxChoices && score<=choices.back().score)return;
  auto old=std::find_if(choices.begin(),choices.end(),[&](const auto& c){return c.word==word;});
  if(old!=choices.end()){if(old->score>=score)return;choices.erase(old);}
  auto pos=std::find_if(choices.begin(),choices.end(),[&](const auto& c){return c.score<score;});
  choices.insert(pos,{std::string(word),std::string(reading),score});
  if(choices.size()>MaxChoices)choices.pop_back();
}
}
Dictionary::Dictionary(){reset();}
void Dictionary::reset(){ attach(basicDictionary,sizeof basicDictionary); }
bool Dictionary::attach(const uint8_t* p,size_t n) {
  if(!p || n<12 || n>4*1024*1024 || memcmp(p,"PIM1",4) || little(p+4)!=n-12 ||
     crc32(p+12,n-12)!=little(p+8))return false;
  auto end=p+n;p+=12;decltype(buckets_) buckets{};unsigned next=0;
  while(p!=end){
    if(end-p<4)return false;
    unsigned k=p[0],s=p[1],t=p[2];if(!k || k>MaxKeys+1 || !s || s>120 || t>120 || end-p<4+k+s+t)return false;
    unsigned first=bucket(char(p[4]));
    if(first>26 || first+1<next)return false;
    for(unsigned i=first==26?1:0;i<k;++i)if(p[4+i]<'a'||p[4+i]>'z')return false;
    while(next<=first)buckets[next++]=p;
    p+=4+k+s+t;
  }
  while(next<buckets.size())buckets[next++]=end;
  buckets_=buckets;return true;
}
void Session::clear(){keys_.clear();labels_.clear();spelling_.clear();filter_.clear();choices_.clear();}
void Session::begin(bool password){clear();password_=password;chinese_=!password;parts_=traditional_=false;}
Result Session::toggle(){clear();if(!password_)chinese_=!chinese_;return {Change::Cancel,{}};}
Result Session::toggleTraditional(const Dictionary& d,const Learning& l){
  if(password_)return {Change::Pass,{}};
  traditional_=!traditional_;evaluate(d,l);return {Change::Candidates,{}};
}
Result Session::toggleParts(const Dictionary&,const Learning&){
  if(password_)return {Change::Pass,{}};
  clear();chinese_=true;parts_=!parts_;return {Change::Candidates,{}};
}
Result Session::cancel(){
  if(spelling_.empty() && choices_.empty())return {Change::Pass,{}};
  clear();return {Change::Cancel,{}};
}
Result Session::backspace(const Dictionary& d,const Learning& l){
  if(keys_.empty()){clear();return {Change::Pass,{}};}
  keys_.pop_back();spelling_.resize(spelling_.size()-labels_.back().size());labels_.pop_back();
  filter_.clear();evaluate(d,l);return {Change::Composing,{}};
}
Result Session::type(std::string_view letters,const Dictionary& d,const Learning& l){
  if(letters.empty())return {Change::Pass,{}};
  if(!chinese_)return {Change::Commit,std::string(letters)};
  uint32_t mask=0;
  for(char c:letters){
    if(c<'a'||c>'z'){
      if(!keys_.empty())return {Change::Composing,{}};
      clear();return {Change::Commit,std::string(letters)};
    }
    mask|=1u<<(c-'a');
  }
  if(keys_.size()<MaxKeys){
    keys_.push_back(mask);labels_.emplace_back(letters.size()==1?std::string(letters):"["+std::string(letters)+"]");
    spelling_+=labels_.back();filter_.clear();evaluate(d,l);
  }
  return {Change::Composing,{}};
}
void Session::filterReading(std::string reading,const Dictionary& d,const Learning& l){
  filter_=std::move(reading);evaluate(d,l);
}
void Session::evaluate(const Dictionary& d,const Learning& learned){
  choices_.clear();const auto n=keys_.size();if(!n)return;
  struct Path {int score=std::numeric_limits<int>::min();std::string word,reading;};
  std::vector<Path> paths(n+1);paths[0].score=0;
  for(unsigned start=0;start<n;++start){
    if(paths[start].score==std::numeric_limits<int>::min() || (parts_ && start))continue;
    for(unsigned b=0;b<27;++b){
      if(parts_ ? b!=26 : (b==26 || !(keys_[start]&(1u<<b))))continue;
      d.visit(b,[&](const Dictionary::Entry& e){
        auto key=e.key;if(parts_)key.remove_prefix(1);
        if(key.empty() || key.size()>n-start)return;
        for(unsigned j=0;j<key.size();++j)if(!(keys_[start+j]&(1u<<(key[j]-'a'))))return;
        size_t end=start+key.size();
        auto word=traditional_?e.trad:e.simple;
        int score=paths[start].score+int(e.weight)-192;
        if(!start && end==n){
          for(auto& freq:learned)if(freq.word==word)score+=int(std::min(48u,freq.uses*6));
          if(filter_.empty() || key==filter_)offer(choices_,word,key,score);
        }
        if(score>paths[end].score){
          paths[end].score=score;paths[end].word=paths[start].word;paths[end].word+=word;
          paths[end].reading=paths[start].reading;paths[end].reading+=key;
        }
      });
    }
  }
  if(!paths[n].word.empty() && (filter_.empty() || paths[n].reading==filter_))
    offer(choices_,paths[n].word,paths[n].reading,paths[n].score);
}
Result Session::choose(unsigned i,const Dictionary& d,Learning& l){
  if(i>=choices_.size() || password_)return {Change::Pass,{}};
  std::string word=choices_[i].word;clear();
  auto it=std::find_if(l.begin(),l.end(),[&](const auto& f){return f.word==word;});
  unsigned uses=1;if(it!=l.end()){uses=std::min(255u,it->uses+1);l.erase(it);}
  l.push_back({word,uses});if(l.size()>96)l.erase(l.begin());
  // Predict only continuations of the confirmed word. Keep committed text out of preedit.
  for(unsigned b=0;b<26;++b)d.visit(b,[&](const Dictionary::Entry& e){
    auto text=traditional_?e.trad:e.simple;
    if(text.size()>word.size() && text.substr(0,word.size())==word)
      offer(choices_,text.substr(word.size()),{},int(e.weight));
  });
  return {Change::Commit,std::move(word)};
}
}
