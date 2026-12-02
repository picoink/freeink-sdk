#pragma once
#include "OrderedInput.h"

namespace freeink {
// A164 Normal mode. Register and layout reference: M5Stack Tab5 Keyboard
// UserDemo, components/m5_tab5_keyboard_component and m5tab5_keyboard_def.h.
class Tab5Keyboard {
 public:
  bool connected() const { return connected_; }
  // Transport owns the device handle. read/write each perform one register transaction.
  template<class Transport, class Emit>
  void poll(Transport& bus, uint32_t now, Emit emit) {
    if (!connected_) {
      if (retry_ && uint32_t(now - lastAttempt_) < 1000) return;
      retry_ = true;
      lastAttempt_ = now;
      uint8_t mode;
      if (!bus.available() || !bus.read(0x10, mode) || (mode != 0 && !bus.write(0x10, 0)) ||
          !bus.write(0x02, 0)) return;
      connected_ = true;
    }
    uint8_t count;
    if (!bus.read(0x02, count)) { disconnect(now, emit); return; }
    // A full hardware FIFO cannot distinguish exactly 32 edges from a lost release.
    if (count >= 32) {
      if (!bus.write(0x02, 0)) { disconnect(now, emit); return; }
      resetKeys();
      OrderedInput reset{};
      reset.dropped = count;
      emit(reset);
      return;
    }
    while (count--) {
      uint8_t edge;
      if (!bus.read(0x20, edge)) { disconnect(now, emit); return; }
      if (edge == 0xff) break;
      OrderedInput event{};
      if (decode(edge, now, event) && !emit(event)) {
        // Host capture overflow. Reconnect and discard stale key edges.
        connected_ = retry_ = false;
        resetKeys();
        return;
      }
    }
  }

 private:
  bool connected_ = false, retry_ = false;
  uint32_t lastAttempt_ = 0, shiftAt_ = 0;
  uint16_t down_[5]{};
  bool shiftUsed_ = false, oneUpper_ = false, caps_ = false;
  bool held(unsigned row, unsigned col) const { return (down_[row] & (1u << col)) != 0; }
  void resetKeys() {
    for (auto& row : down_) row = 0;
    shiftUsed_ = oneUpper_ = caps_ = false;
  }
  template<class Emit> void disconnect(uint32_t now, Emit emit) {
    connected_ = false;
    lastAttempt_ = now;
    resetKeys();
    emit(OrderedInput{OrderedInput::Reset});
  }

 public:
  // Decode one Normal-mode FIFO byte, including modifier releases.
  bool decode(uint8_t edge, uint32_t now, OrderedInput& event) {
    const unsigned row = (edge >> 4) & 7, col = edge & 15;
    if (row >= 5 || col >= 14) return false;
    const bool pressed = (edge & 0x80) != 0;
    if (held(row, col) == pressed) return false;
    down_[row] ^= uint16_t(1u << col);
    const unsigned id = row * 14 + col;
    if (id == 43) {  // Aa: hold, tap for one character, double tap to lock.
      if (pressed) {
        shiftUsed_ = caps_ || (oneUpper_ && uint32_t(now - shiftAt_) < 2000);
        if (shiftUsed_) caps_ = !caps_;
        oneUpper_ = false;
        shiftAt_ = now;
      } else if (!shiftUsed_ && uint32_t(now - shiftAt_) < 500) {
        oneUpper_ = true;
        shiftAt_ = now;
      }
      return false;
    }
    if (!pressed || id == 42 || id == 56 || id == 57) return false;
    const bool shift = held(3, 1);
    shiftUsed_ |= shift;
    event.pressed = true;
    if (held(4, 0) || held(4, 1)) {
      if (!held(4, 0) || held(4, 1)) return false;
      switch (id) {
        case 0: event.kind = OrderedInput::Launcher; return true;       // Ctrl+Esc
        case 32: event.kind = OrderedInput::CleanRefresh; return true; // Ctrl+R
        case 69: event.button=OrderedInput::Language; break;
        case 45: event.button=OrderedInput::Save; break;
        case 58: event.button=OrderedInput::Undo; break;
        case 34: event.button=OrderedInput::Redo; break;
        case 60: event.button=OrderedInput::Copy; break;
        case 59: event.button=OrderedInput::Cut; break;
        case 61: event.button=OrderedInput::Paste; break;
        case 44: event.button=OrderedInput::SelectAll; break;
        case 47: event.button=OrderedInput::Find; break;
        default: return false;
      }
      event.kind=OrderedInput::KeyboardKey;return true;
    }
    event.kind = OrderedInput::KeyboardKey;
    switch (id) {
      case 0: event.button = 0; return true;   // Back
      case 55: event.button = 1; return true;  // Confirm
      case 66: event.button = 2; return true;  // Left
      case 68: event.button = 3; return true;  // Right
      case 53: event.button = 4; return true;  // Up
      case 67: event.button = 5; return true;  // Down
      case 13: event.button = OrderedInput::Delete; return true;
      case 41: event.button = OrderedInput::Backspace; return true;
      case 28: event.button = shift || oneUpper_ ? OrderedInput::FocusPrevious : OrderedInput::FocusNext;
               oneUpper_ = false; return true;
    }
    static constexpr char base[5][15] = {
        " 1234567890-+ ", "\x60!@#$%^&*()[]\\", " qwertyuiop;' ", "  asdfghjkl _ ", "  zxcvbnm.    "};
    static constexpr char symbol[5][15] = {
        "", "~?      /<>{}|", "           :\"", "            =", "         ,"};
    const bool sym = held(3, 0);
    char ch = sym ? symbol[row][col] : base[row][col];
    if (sym && (!ch || ch == ' ')) return false;
    if (!sym && (shift || oneUpper_ || caps_) && ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    if (!sym) oneUpper_ = false;
    event.kind = OrderedInput::Text;
    event.button = uint8_t(ch);
    return true;
  }
};
}
