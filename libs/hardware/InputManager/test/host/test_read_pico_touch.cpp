#include <InputManager.h>
#include <cassert>
#include <algorithm>

using freeink::read_pico::Point;
namespace {
Point frame[2]{};
uint8_t contacts;
bool power, fail;
void advance(InputManager& input, unsigned ticks = 1) {
  while (ticks--) { fakeNow = uint32_t(fakeNow + 20); input.update(); }
}
}
extern "C" void read_pico_peripherals_begin() {}
namespace freeink::read_pico {
bool touchBegin() { return true; }
bool touchSleep() { return true; }
bool powerKeyPressed() { return power; }
bool touchRead(Point (&out)[2], uint8_t& count) {
  std::copy_n(frame, contacts, out);
  count = contacts;
  return !fail;
}
}
int main() {
  InputManager input;
  input.begin();
  input.setHomeLongPressMs(500);
  assert(input.hasTouch() && input.supportsMultiTouch());
  assert(input.hasCenterKeyLauncherHold() && !input.hasOuterKeyLauncherChord());
  contacts = 1;
  frame[0] = {7, 0, 1215};
  advance(input);
  auto point = input.getTouchPoint();
  assert(point.valid && point.x == 1215 && point.y == 683);
  frame[1] = {2, 683, 0};
  contacts = 2;
  advance(input);
  auto both = input.getTouchSnapshot();
  assert(both.count == 2 && both.points[1].id == 2 && both.points[1].point.y == 0);
  contacts = 0;
  advance(input, 4);
  for (auto x : {0, 159, 160, 319, 320, 479, 480}) {
    contacts = 1;
    frame[0] = {1, uint16_t(x), 1300};
    advance(input, 4);
    assert(!input.wasPressed(InputManager::BTN_UP) && !input.wasPressed(InputManager::BTN_DOWN));
    assert(input.isHomeKeyDown() == (x >= 160 && x < 320));
    contacts = 0;
    advance(input);
    assert(input.wasPressed(InputManager::BTN_UP) == (x < 160));
    assert(input.wasHomeKeyTapped() == (x >= 160 && x < 320));
    assert(input.wasPressed(InputManager::BTN_DOWN) == (x >= 320 && x < 480));
    advance(input);
  }
  for (bool staggered : {false, true}) {
    frame[0] = {1, 450, 1300}; frame[1] = {2, 20, 1300};
    if (staggered) { contacts = 1; advance(input); }
    contacts = 2; advance(input);
    assert(!input.wasLauncherRequested());
    advance(input); assert(!input.wasLauncherRequested());
    contacts = 1; advance(input); contacts = 0; advance(input);
    assert(!input.wasPressed(InputManager::BTN_UP) && !input.wasPressed(InputManager::BTN_DOWN));
  }
  auto middleDown = [&]() {
    contacts = 1; frame[0] = {1, 200, 1300}; advance(input);
    assert(input.isHomeKeyDown() && !input.wasLauncherRequested());
  };
  auto assertNoMiddleAction = [&]() {
    assert(!input.wasHomeKeyTapped() && !input.wasHomeKeyLongPressed() && !input.wasLauncherRequested());
  };
  // A quick double tap is two immediate Back events.
  for (int i = 0; i < 2; ++i) {
    middleDown(); contacts = 0; advance(input);
    assert(input.wasHomeKeyTapped() && !input.wasLauncherRequested());
  }
  middleDown(); fakeNow += 479; contacts = 0; advance(input);
  assert(input.wasHomeKeyTapped() && !input.wasLauncherRequested());
  // Fire exactly once while held, even across the 32-bit timer wrap.
  fakeNow = UINT32_MAX - 260;
  middleDown(); advance(input, 24); assertNoMiddleAction();
  advance(input);
  assert(input.wasLauncherRequested() && !input.wasHomeKeyTapped() && !input.wasHomeKeyLongPressed());
  for (int i = 0; i < 30; ++i) { advance(input); assertNoMiddleAction(); }
  contacts = 0; advance(input); assertNoMiddleAction();
  // Polling may resume with a lift as the first sample past the deadline.
  middleDown(); fakeNow += 480; contacts = 0; advance(input);
  assert(input.wasLauncherRequested() && !input.wasHomeKeyTapped() && !input.wasHomeKeyLongPressed());
  advance(input); assertNoMiddleAction();
  // A different finger, a slide or a second contact cancels the hold.
  for (int change = 0; change < 3; ++change) {
    middleDown(); advance(input, 8);
    if (change == 0) frame[0].id = 3;
    if (change == 1) frame[0].x = 10;
    if (change == 2) { contacts = 2; frame[1] = {2, 20, 1300}; }
    for (int i = 0; i < 30; ++i) { advance(input); assertNoMiddleAction(); }
    contacts = 0; advance(input); assertNoMiddleAction();
    assert(!input.wasPressed(InputManager::BTN_UP));
  }
  contacts = 1; frame[0] = {1, 20, 1300}; advance(input);
  frame[0].x = 170; advance(input); contacts = 0; advance(input);
  assert(!input.wasHomeKeyTapped() && !input.wasPressed(InputManager::BTN_UP));
  contacts = 1; frame[0] = {1, 200, 1300}; advance(input);
  fail = true;
  advance(input, 30);
  assert(!input.isHomeKeyDown()); assertNoMiddleAction();
  fail = false; contacts = 0; advance(input); assertNoMiddleAction();
  assert(input.prepareForDeepSleep());
  power = true;
  advance(input, 4);
  assert(input.isPressed(InputManager::BTN_POWER));
}
