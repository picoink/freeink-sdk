#include <InputManager.h>
#include <cassert>
#include <algorithm>

using freeink::read_pico::Point;
namespace {
Point frame[2]{};
uint8_t contacts;
bool power, fail;
void advance(InputManager& input, unsigned ticks = 1) {
  while (ticks--) { fakeNow += 20; input.update(); }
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
  assert(input.hasTouch() && input.supportsMultiTouch());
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
    assert(input.wasLauncherRequested());
    advance(input); assert(!input.wasLauncherRequested());
    contacts = 1; advance(input); contacts = 0; advance(input);
    assert(!input.wasPressed(InputManager::BTN_UP) && !input.wasPressed(InputManager::BTN_DOWN));
  }
  contacts = 1; frame[0] = {1, 20, 1300}; advance(input);
  frame[0].x = 170; advance(input); contacts = 0; advance(input);
  assert(!input.wasHomeKeyTapped() && !input.wasPressed(InputManager::BTN_UP));
  contacts = 1; frame[0] = {1, 200, 1300}; advance(input);
  fail = true;
  advance(input, 10);
  assert(!input.isHomeKeyDown() && !input.wasHomeKeyTapped());
  assert(input.prepareForDeepSleep());
  power = true;
  advance(input, 4);
  assert(input.isPressed(InputManager::BTN_POWER));
}
