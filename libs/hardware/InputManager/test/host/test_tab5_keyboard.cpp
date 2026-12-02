#include "Tab5Keyboard.h"
#include <cassert>
#include <deque>
#include <vector>
#include <string>

using freeink::OrderedInput;
using freeink::Tab5Keyboard;

struct Bus {
  bool online = true;
  int probes = 0;
  uint8_t mode = 1;
  std::deque<uint8_t> fifo;
  bool available() { ++probes; return online; }
  bool read(uint8_t reg, uint8_t& byte) {
    if (!online) return false;
    if (reg == 0x10) byte = mode;
    else if (reg == 2) byte = fifo.size();
    else {
      assert(reg == 0x20 && !fifo.empty());
      byte = fifo.front();
      fifo.pop_front();
    }
    return true;
  }
  bool write(uint8_t reg, uint8_t byte) {
    assert(byte == 0);
    if (reg == 0x10) mode = byte;
    else { assert(reg == 2); fifo.clear(); }
    return online;
  }
  void edge(unsigned id, bool pressed) { fifo.push_back((pressed ? 0x80 : 0) | ((id / 14) << 4) | (id % 14)); }
  void tap(unsigned id) { edge(id, true); edge(id, false); }
};

int main() {
  Bus bus;
  Tab5Keyboard kb;
  std::vector<OrderedInput> events;
  std::string typed;
  bool accept = true;
  auto poll = [&](uint32_t ms) {
    kb.poll(bus, ms, [&](OrderedInput e) {
      events.push_back(e);
      if (e.kind == OrderedInput::Text) typed.push_back(e.button);
      return accept;
    });
  };
  bus.online = false;
  poll(5); poll(10); assert(bus.probes == 1 && !kb.connected());
  bus.online = true;
  bus.tap(44); poll(1005); assert(bus.mode == 0 && typed.empty() && kb.connected());
  bus.edge(43,true); bus.tap(44); bus.edge(43,false); bus.tap(44);
  bus.edge(42,true); bus.tap(22); bus.tap(39); bus.tap(54); bus.edge(42,false);
  poll(1015); assert(typed == "Aa/:=");
  bus.tap(43); bus.tap(29); bus.tap(29);
  bus.tap(43); bus.tap(43); bus.tap(29); bus.tap(29); bus.tap(43); bus.tap(29);
  poll(1025); assert(typed == "Aa/:=QqQQq");
  bus.tap(28); bus.edge(43,true); bus.tap(28); bus.edge(43,false);
  bus.edge(56,true); bus.tap(0); bus.edge(56,false);
  bus.tap(0); bus.tap(55); bus.tap(66); bus.tap(68); bus.tap(53); bus.tap(67); bus.tap(41); bus.tap(13);
  events.clear(); poll(1035);
  assert(events.size() == 11 && events[2].kind == OrderedInput::Launcher);
  const int nav[]{7,8,-1,0,1,2,3,4,5,9,10};
  for (unsigned i = 0; i < events.size(); ++i)
    if (i != 2) assert(events[i].kind == OrderedInput::KeyboardKey && events[i].button == nav[i]);
  events.clear(); typed.clear();
  bus.edge(56,true); bus.edge(32,true); bus.edge(32,true); bus.edge(32,false);
  bus.edge(57,true); bus.tap(32); bus.edge(57,false); bus.edge(56,false);
  bus.tap(32); poll(1040);
  assert(events.size() == 2 && events[0].kind == OrderedInput::CleanRefresh && typed == "r");
  // Bursts retain FIFO order. Duplicate edges, invalid coordinates and the empty sentinel emit nothing.
  typed.clear();
  for (int id = 29; id <= 40; ++id) bus.tap(id);
  bus.edge(44,true); bus.edge(44,true); bus.edge(44,false);
  bus.fifo.push_back(0xfe); bus.fifo.push_back(0xff);
  poll(1045); assert(typed == "qwertyuiop;'a");
  bus.edge(43,true); poll(1055);
  bus.online = false; poll(1065); assert(!kb.connected() && events.back().kind == OrderedInput::Reset);
  bus.online = true; poll(2065); bus.tap(44); poll(2075); assert(typed.back() == 'a');
  bus.edge(56,true); poll(2085);
  for (unsigned i = 0; i < 16; ++i) bus.tap(44);
  poll(2095); assert(events.back().dropped == 32 && bus.fifo.empty());
  bus.tap(0); poll(2105); assert(events.back().kind == OrderedInput::KeyboardKey);
  accept = false; bus.edge(43,true); bus.tap(44); poll(2115);
  accept = true; poll(2125); bus.tap(44); poll(2135); assert(typed.back() == 'a');
}
