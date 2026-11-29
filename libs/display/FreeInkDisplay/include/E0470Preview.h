#pragma once
#if FREEINK_E0470_PICKER
#include <epdiy.h>
#include <epd_metrics.h>
namespace freeink {
enum class PreviewMode { Text24, Follow8, Continuous };
struct PreviewState {
  EpdRect area{};
  PreviewMode mode{};
  int lineUs=0; // zero uses the board's native timing
  int8_t* debt=nullptr;
  bool pending=false;
  EpdMetrics metrics{};
  EpdDrawError error=EPD_DRAW_SUCCESS;
};
// One idle presentation owner. The initial region must be optically synchronized.
bool previewBegin(PreviewState&, EpdRect, PreviewMode, int lineUs);
bool previewSubmit(PreviewState&, const uint8_t* binary, int stride);
bool previewBusy();
void previewEnd(PreviewState&);
}
#endif
