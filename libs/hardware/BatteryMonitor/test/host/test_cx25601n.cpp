#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <Cx25601n.h>
#include <driver/usb_serial_jtag.h>
#include <array>
#include <cassert>
#include <cstdio>

static std::array<std::array<uint8_t, 256>, 128> regs;
static int operations = 0, failAt = 0;
static unsigned unlockStep = 0;
static bool failCurrent = false, failPhase = false;
static bool fail() { return ++operations == failAt; }
bool hostI2cWrite(uint8_t addr, const std::vector<uint8_t>& bytes) {
  if (fail()) return false;
  for (size_t i = 1; i < bytes.size(); ++i) {
    const uint8_t reg = bytes[0] + i - 1, value = bytes[i];
    if (addr == 0x6B && reg == 0x70) {
      const uint8_t sequence[] = {0, 0x50, 0x57, 0x44};
      if (value == 0) unlockStep = 0;
      if (value == sequence[unlockStep]) ++unlockStep;
      regs[addr][reg] = unlockStep == 4 ? 3 : 0;
      if (unlockStep == 4) unlockStep = 0;
    } else regs[addr][reg] = value;
  }
  return true;
}
bool hostI2cRead(uint8_t addr, uint8_t reg, uint8_t* out, size_t size) {
  if (fail() || (failCurrent && addr == 0x55 && reg == 0x0C) ||
      (failPhase && addr == 0x6B && reg == 0x1E)) return false;
  for (size_t i = 0; i < size; ++i) out[i] = regs[addr][reg + i];
  return true;
}
static void reset() {
  operations = failAt = unlockStep = 0;
  regs = {};
  regs[0x20][0] = regs[0x20][1] = 0xFF;
  freeink::metalio_plus::readyFlag() = true;
}
static void checkBatteryReadings() {
  BatteryMonitor monitor;
  auto sample = [&](int16_t current, uint16_t mv, uint8_t phaseAndInput) {
    regs[0x55][0x08] = uint8_t(mv);
    regs[0x55][0x09] = uint8_t(mv >> 8);
    regs[0x55][0x0C] = uint8_t(current);
    regs[0x55][0x0D] = uint8_t(uint16_t(current) >> 8);
    regs[0x55][0x2C] = 100;  // An uncalibrated gauge must not hide the indicator.
    regs[0x6B][0x1E] = phaseAndInput;
    auto s = monitor.readStatus();
    assert(s.currentKnown == !failCurrent);
    if (s.currentKnown) assert(s.currentMilliamps == current);
    assert(monitor.isCharging() == s.charging);
    bool known = false;
    assert(monitor.isExternalPowerPresent(&known) == s.externalPower && known == s.externalPowerKnown);
    uint16_t percent = 1234;
    assert(monitor.readPercentageChecked(percent) == s.percentageKnown);
    assert(percent == (s.percentageKnown ? s.percentage : 1234));
    assert(monitor.readPercentage() == s.percentage);
    return s;
  };
  hostMillis = 1000;
  auto s = sample(80, 3702, 0);
  assert(!s.percentageKnown && !s.chargingKnown && s.externalPower);
  hostMillis = 3000;
  for (int16_t current : {-300, -5, 0, 5, 6, 240}) {
    s = sample(current, 3702, 0x10);  // CV with unclassified VBUS
    assert(s.percentageKnown && s.percentage == 50);  // Discharge curve, then direction change.
    assert(s.chargingKnown && s.charging == (current > 5));
    assert(s.externalPowerKnown && s.externalPower);
  }
  s = sample(0, 3702, 0);  // Charge-only adapter pauses below full.
  assert(s.chargingKnown && !s.charging && s.externalPowerKnown && s.externalPower);
  s = sample(-150, 3702, 0);  // Unplugging starts net discharge.
  assert(!s.externalPower);
  s = sample(0, 3702, 0);
  assert(!s.externalPowerKnown);
  s = sample(-150, 3702, 7);
  assert(s.externalPowerKnown && !s.externalPower && !s.charging);
  failPhase = true;
  s = sample(100, 3702, 0);
  assert(s.chargingKnown && s.charging && s.externalPowerKnown && s.externalPower);
  failCurrent = true;
  s = sample(100, 3702, 0);
  assert(!s.chargingKnown && !s.percentageKnown && !s.externalPowerKnown);
  failPhase = false;
  s = sample(100, 3702, 0x13);
  assert(!s.chargingKnown && s.externalPowerKnown && s.externalPower);
  failCurrent = false;
  s = sample(100, 65535, 0);
  assert(!s.millivoltsKnown && !s.chargingKnown && !s.percentageKnown && s.externalPower);

  // Reach the last display step below full, then exercise the hold, interrupted
  // samples and the separate exit threshold without changing the charging IC.
  for (int i = 0; i < 200; ++i) {
    hostMillis += 2000;
    s = sample(80, 4299, 0);
  }
  assert(s.percentage == 95 && s.charging && !s.fullInferred);
  for (int i = 0; i < 15; ++i) {
    hostMillis += 2000;
    s = sample(80, 4300, 0);
    assert(s.charging && s.percentage == 95);
  }
  hostMillis += 10000;  // A gap cannot count as uninterrupted time above 4300 mV.
  assert(sample(80, 4300, 0).charging);
  for (int i = 0; i < 14; ++i) {
    hostMillis += 2000;
    assert(sample(80, 4300, 0).charging);
  }
  failCurrent = true;
  assert(!sample(80, 4300, 0).chargingKnown);
  failCurrent = false;
  for (int i = 0; i < 15; ++i) {
    hostMillis += 2000;
    assert(sample(80, 4300, 0).charging);
  }
  hostMillis += 2000;
  s = sample(80, 4300, 0);
  assert(s.percentage == 100 && !s.charging && s.chargingKnown && s.fullInferred);
  s = sample(0, 4300, 0);  // Adapter no longer classified after charge terminates.
  assert(!s.charging && s.externalPowerKnown && s.externalPower && s.fullInferred);
  s = sample(-150, 4300, 0);
  assert(!s.charging && !s.externalPower && !s.fullInferred);
  s = sample(0, 4300, 0);
  assert(!s.externalPowerKnown);  // A quiet gauge cannot establish a new connection.
  hostUsbConnected = true;
  s = sample(0, 4300, 0);
  assert(!s.charging && s.externalPower && s.fullInferred);
  s = sample(0, 4300, 7);
  assert(s.externalPowerKnown && !s.externalPower);  // Sourcing VBUS in OTG.
  hostUsbConnected = false;
  s = sample(80, 4280, 0);
  assert(s.percentage == 100 && !s.charging && s.fullInferred);
  s = sample(80, 4279, 0);
  assert(s.percentage == 95 && s.charging && !s.fullInferred);
}

int main() {
  using Charger = freeink::Cx25601n;
  reset();
  checkBatteryReadings();
  reset();
  Charger charger;
  assert(charger.begin());
  const int count = operations;
  assert(regs[0x6B][0x70] == 0 && (regs[0x6B][0x16] & 0x20));
  assert(((regs[0x6B][4] >> 3) | ((regs[0x6B][5] & 15) << 5)) * 10 == 4400);
  for (uint16_t nominal : {500, 1000, 1500}) {
    uint16_t actual = 0;
    assert(charger.setCurrent(nominal) && charger.getCurrent(actual));
    assert(actual == nominal / 80 * 80 && (regs[0x6B][0x16] & 0x20));
  }
  assert(!charger.setCurrent(0) && !charger.setCurrent(4000));
  Charger::Status status;
  regs[0x6B][0x1E] = 0x13;
  assert(Charger::readStatus(status) && status.charging() && status.externalPower());
  regs[0x6B][0x1E] = 0x10; // Real board: charging, but DP/DM classification is zero.
  assert(Charger::readStatus(status) && status.charging() && status.externalPower() && status.externalPowerKnown());
  regs[0x6B][0x1E] = 0;
  assert(Charger::readStatus(status) && !status.externalPowerKnown());
  regs[0x6B][0x1E] = 7;
  assert(Charger::readStatus(status) && !status.externalPower());
  assert(charger.service(3000, true, 0, true) == Charger::ServiceResult::Ok); // OTG is not an unplugged cell.
  regs[0x6B][0x1E] = 0;
  assert(charger.service(3000, true, 5, true) == Charger::ServiceResult::ShutdownRequested);
  assert(charger.service(0, false, 0, false) == Charger::ServiceResult::Ok);
  assert(regs[0x6B][0x14] & 4); // Unknown voltage retains termination.
  regs[0x6B][0x1E] = 3;
  assert(charger.service(4200, true, 80, true) == Charger::ServiceResult::Ok);
  assert(!(regs[0x6B][0x14] & 4) && (regs[0x6B][0x16] & 0x20));
  for (int i = 1; i <= count; ++i) {
    reset(); failAt = i;
    assert(!charger.begin() && !charger.present());
    assert(regs[0x6B][0x70] == 0);
    failAt = 0;
    assert(charger.begin());
  }
  assert(charger.enterShipMode() && regs[0x6B][0x18] == 1);
  printf("CX25601N current, status, termination, recharge, cutoff and %d init fault points passed\n", count);
}
