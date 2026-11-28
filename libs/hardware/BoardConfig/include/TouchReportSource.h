#pragma once
#include <stdint.h>

namespace freeink {
// A board that owns the touch controller's bus and reset line supplies these
// operations. Coordinates and contact IDs are the native controller report.
struct TouchReportPoint { uint8_t id; uint16_t x, y; };
struct TouchReportSource {
  bool (*begin)();
  bool (*read)(TouchReportPoint (&points)[2], uint8_t& count);
  bool (*sleep)();
};
}
