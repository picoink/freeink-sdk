#include "FreeInkIME.h"
#include "FreeInkIMEKeyboard.h"
#include <algorithm>
#include <cassert>
#include <set>
#include <string>
using namespace freeink::ime;
int main(){
  Dictionary dict;Session session;Learning learned;
  auto spell=[&](const char* text){for(;*text;++text)session.type(std::string(1,*text),dict,learned);};
  auto has=[&](const char* word){return std::find_if(session.choices().begin(),session.choices().end(),[&](const Choice& c){return c.word==word;})!=session.choices().end();};
  session.begin();spell("nihaoshijie");assert(has("你好世界"));
  auto word=session.choose(0,dict,learned);assert(word.text=="你好世界" && learned.size()==1);
  session.begin();session.toggleParts(dict,learned);spell("riyue");assert(has("明"));
  session.begin();session.toggleTraditional(dict,learned);spell("xuexi");assert(has("學習"));
  session.begin();for(auto letters:{"mno","ghi","ghi","abc","mno"})session.type(letters,dict,learned);
  assert(has("你好"));session.filterReading("nihao",dict,learned);assert(has("你好"));
  session.cancel();assert(session.choices().empty());session.begin(true);
  assert(!session.chinese() && session.type("a",dict,learned).text=="a");
  session.toggle();session.toggleParts(dict,learned);assert(!session.chinese() && session.choices().empty());
  assert(session.choose(0,dict,learned).change==Change::Pass && learned.size()==1);
  unsigned counts[]={26,14,18,9};
  for(unsigned layout=0;layout<4;++layout){
    std::set<char> chars;unsigned count=0;
    for(auto k=keys(layout,false,false,false);*k;++k)if(**k){
      ++count;for(char c:std::string(*k))if(c!='.')chars.insert(c);
    }
    assert(count==counts[layout] && chars.size()==26);
  }
  uint8_t corrupt[12]{};assert(!dict.attach(corrupt,sizeof corrupt));
  session.begin();spell("nihao");assert(has("你好"));
}
