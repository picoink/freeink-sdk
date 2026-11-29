#pragma once

#include <Arduino.h>

namespace freeink::metalio_plus {

// The storage and debug PHYs share one cable. Keep the host detached for
// 250 ms on the storage route before reconnecting or switching back to debug.
inline void routeUsbStorage(bool active) {
  constexpr int routePin = 36;
  constexpr unsigned detachMs = 250;
  if (!active) delay(detachMs);
  pinMode(routePin, OUTPUT);
  digitalWrite(routePin, active ? LOW : HIGH);
  if (active) delay(detachMs);
}

}  // namespace freeink::metalio_plus
