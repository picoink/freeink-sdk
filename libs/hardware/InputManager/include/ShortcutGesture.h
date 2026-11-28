#pragma once
#include <stdint.h>
namespace freeink {
// Timestamped edges preserve gestures even when e-paper rendering blocks the UI.
// A single click is emitted only after the double-click window has closed.
class ShortcutGesture {
 public:
  enum Event { CleanRefresh, LongPress, Launcher };
  static constexpr uint32_t DoubleClickMs = 350, LongPressMs = 700;
  void reset() { down_ = pending_ = long_ = second_ = false; }
  template<class Emit> void edge(bool pressed, uint32_t at, Emit emit) {
    if (pressed == down_) return;
    if (pressed) {
      if (pending_ && uint32_t(at - releasedAt_) > DoubleClickMs) {
        pending_ = false; emit(CleanRefresh);
      }
      second_ = pending_; down_ = true; long_ = false; pressedAt_ = at;
    } else {
      down_ = false;
      if (!long_ && uint32_t(at - pressedAt_) >= LongPressMs) {
        pending_ = false; emit(LongPress); long_ = true;
      }
      if (long_) { second_ = false; return; }
      if (second_ && uint32_t(at - releasedAt_) <= DoubleClickMs) {
        pending_ = second_ = false; emit(Launcher);
      } else {
        if (pending_) emit(CleanRefresh);
        pending_ = true; releasedAt_ = at; second_ = false;
      }
    }
  }
  template<class Emit> void poll(uint32_t now, Emit emit) {
    if (down_ && !long_ && uint32_t(now - pressedAt_) >= LongPressMs) {
      long_ = true; pending_ = false; emit(LongPress);
    }
    if (!down_ && pending_ && uint32_t(now - releasedAt_) > DoubleClickMs) {
      pending_ = false; emit(CleanRefresh);
    }
  }
 private:
  bool down_ = false, pending_ = false, long_ = false, second_ = false;
  uint32_t pressedAt_ = 0, releasedAt_ = 0;
};
}
