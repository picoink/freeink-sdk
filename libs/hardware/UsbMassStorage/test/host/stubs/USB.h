#pragma once
#include <cstdint>
using esp_event_base_t = const char*;
constexpr int ARDUINO_USB_STARTED_EVENT = 0;
struct FakeUsb {
  bool begin() { return beginOk; }
  bool beginOk = true;
  void (*mounted)(void*, esp_event_base_t, int32_t, void*) = nullptr;
  void onEvent(int, decltype(mounted) cb) { mounted = cb; }
};
inline FakeUsb USB;
