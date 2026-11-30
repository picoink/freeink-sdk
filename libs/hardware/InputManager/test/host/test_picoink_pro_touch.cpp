#include <InputManager.h>
#include <PicoInkProTouch.h>
#include <cassert>
#include <cstring>

namespace {
bool present = true;
uint8_t status = 0xff;
uint16_t rawX = 0, rawY = 0;
void poll(InputManager& input) {
  fakeNow += 20;
  input.update();
}
}
namespace freeink::picoink_pro {
bool touchBegin() { return present; }
void touchStop() {}
bool touchRead(uint8_t reg, uint8_t* data, size_t size) {
  assert(reg == 2 && size == 5);
  uint8_t frame[]{status, uint8_t(rawX >> 8), uint8_t(rawX), uint8_t(rawY >> 8), uint8_t(rawY)};
  std::memcpy(data, frame, sizeof(frame));
  return true;
}
}

int main() {
  InputManager input;
  input.begin();
  assert(input.hasTouch());
  gpioLevels[44] = HIGH;
  poll(input);
  assert(!input.isTouchPressed());  // 0xff is the idle frame immediately after reset.
  const uint16_t corners[][2]{{58,45}, {638,43}, {69,1173}};
  for (const auto& corner : corners) {
    rawX = corner[0];
    rawY = corner[1];
    status = 1;
    poll(input);
    auto point = input.getTouchPoint();
    assert(point.valid && point.x == rawY && point.y == 683 - rawX);
    status = 0;
    poll(input);
    assert(!input.isTouchPressed());
  }
  assert(input.prepareForDeepSleep() && !input.hasTouch());
  InputManager standalone;
  present = false;
  standalone.begin();
  assert(!standalone.hasTouch());
}
