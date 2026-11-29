#pragma once
#include "TouchReportSource.h"

// Board services shared by the hardware libraries. The BSP owns the IDF I2C
// bus and device handles across display power cycles.
extern "C" void read_pico_peripherals_begin(void);
extern "C" bool read_pico_sd_present(void);
namespace freeink::read_pico {
using Point = TouchReportPoint;
struct Battery {
  uint16_t mv, permille;
  bool voltageValid, socValid, chargeKnown, charging, externalPower, fullInferred;
};
enum class Indicator : uint8_t { Off, Red, White, Both };
bool setIndicator(Indicator color, uint8_t brightness, uint16_t fadeMs = 0);
bool releaseIndicator();
bool touchBegin();
bool touchRead(Point (&points)[2], uint8_t& count);
bool touchSleep();
inline constexpr TouchReportSource touchReports{touchBegin, touchRead, touchSleep};
bool powerKeyPressed();
bool batteryRead(Battery&);
bool readAlarm(bool& fired);
bool wokeByAlarm();
bool clockReady();
bool readClock(uint32_t& seconds);
bool writeClock(uint32_t seconds);
bool armAlarm(uint32_t seconds);
bool suspend(bool powerOff);
void resume();
}
