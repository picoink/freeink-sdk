#pragma once

#include <BoardConfig.h>

#if FREEINK_DRIVER_EPDIY
#include <epdiy.h>

namespace freeink {

inline constexpr uint32_t kReadingRailsIdleMs = 8000;

// Optional partial-text scan profile. The display worker owns the LCD from
// begin through end, including the hold-only qualification on first use.
struct ReadingScanTiming {
  int (*selected)();  // zero uses the ordinary board timing
  EpdDrawError (*begin)(int lineUs, EpdiyHighlevelState& state, int temperature);
  void (*end)(int lineUs, bool success);
};

// Board wiring for EpdiyDriver. The board owns its EPDiy board definition
// (power sequencing, LCD bus pins and timing); the SDK owns the framebuffer
// conversion and refresh policy. Geometry comes from the ACTIVE BoardProfile and
// must match `display`.
struct EpdiyConfig {
  const EpdBoardDefinition* board;
  const EpdDisplay_t* display;
  const EpdWaveform* waveform;    // nullptr = display->default_waveform
  enum EpdInitOptions initOptions;
  int vcomMv;                     // VCOM magnitude in mV handed to the board; 0 = board default
  int temperatureC;               // waveform temperature when the board reports none
  bool deferredRefresh = false;   // opt-in SDK worker; other boards retain synchronous behavior
  // Optional complete board waveform for full-panel conditioning and redraw.
  // Must clean unchanged pixels too; a white-only erase is not a full refresh.
  // Unknown optical state still takes the checked clear/recovery path.
  const EpdWaveform* fullRefreshWaveform = nullptr;
  enum EpdDrawMode fullRefreshMode = MODE_GC16;
  const EpdWaveform* readingWaveform = nullptr; // Four-gray targets, all sixteen source levels.
  bool (*railsReady)() = nullptr;  // verify board-managed PG/VCOM before driving any pixels
  uint32_t railsIdleMs = 0;  // Keep rails up across a burst of deferred updates.
  const ReadingScanTiming* readingTiming = nullptr;
};

}  // namespace freeink

#endif  // FREEINK_DRIVER_EPDIY
