#pragma once
#include <cstdint>

namespace freeink {
// Serial diagnostics access these only when the display is idle. Selection
// lasts for this boot. A failed profile cannot be selected again until reset.
struct PicoInkProTimingStatus {
  unsigned lineUs, heldProfiles, failedProfiles, lastProbeUs, lastProbePhases, lastError;
};
bool picoInkProSelectLine(unsigned lineUs);
PicoInkProTimingStatus picoInkProTimingStatus();
}
