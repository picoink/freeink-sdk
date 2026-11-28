#include <ReadPicoHardware.h>
#include <read_pico_board.h>
#include <read_pico_buzzer.h>
#include <read_pico_pmu.h>
#include <esp_timer.h>
#include <cassert>
#include <cstring>

namespace {
pmu_snapshot_t pmu{};
bool online = true, physicalKey, keyTransferOk = true, sensorOn, ioeParked;
int64_t now;
cst836u_mode_t touchMode = CST836U_MODE_NORMAL;
uint16_t lastCommand;
uint8_t payload[8];
}
struct sc7a20h_dev_t {} sensor;
struct cst836u_dev_t {} touch;
int64_t esp_timer_get_time() { return now; }
void read_pico_peripherals_begin() {}
i2c_master_bus_handle_t read_pico_i2c_bus() { return nullptr; }
esp_err_t read_pico_touch_reset() { return 0; }
esp_err_t cst836u_init(i2c_master_bus_handle_t, const cst836u_config_t*, cst836u_handle_t* out) {
  *out = &touch;
  return 0;
}
esp_err_t cst836u_read(cst836u_handle_t, cst836u_touch_t*) { return -1; }
cst836u_mode_t cst836u_get_mode(cst836u_handle_t) { return touchMode; }
esp_err_t cst836u_wake(cst836u_handle_t) { touchMode = CST836U_MODE_NORMAL; return 0; }
esp_err_t cst836u_set_mode(cst836u_handle_t, cst836u_mode_t mode) {
  assert(touchMode != CST836U_MODE_DEEPSLEEP);
  touchMode = mode;
  return 0;
}
esp_err_t sc7a20h_init(i2c_master_bus_handle_t, const sc7a20h_config_t*, sc7a20h_handle_t* out) {
  *out = &sensor;
  sensorOn = true;
  return 0;
}
bool sc7a20h_powered(sc7a20h_handle_t) { return sensorOn; }
esp_err_t sc7a20h_power_up(sc7a20h_handle_t) { sensorOn = true; return 0; }
esp_err_t sc7a20h_power_down(sc7a20h_handle_t) { sensorOn = false; return 0; }
bool read_pico_pmu_ready() { return online; }
esp_err_t read_pico_pmu_poll() { return online ? 0 : -1; }
const pmu_snapshot_t* read_pico_pmu_get() { return &pmu; }
esp_err_t read_pico_pmu_read_key(bool* value) {
  if (!keyTransferOk) return -1;
  *value = physicalKey;
  return 0;
}
esp_err_t read_pico_pmu_cmd(uint16_t code, const uint8_t* data, uint8_t len) {
  lastCommand = code;
  if (len) { assert(len <= sizeof payload); memcpy(payload, data, len); }
  if (code == PMU_CMD_ALARM_SET) pmu.alarm_mode = data[0];
  return 0;
}
esp_err_t read_pico_buzzer_score_stop() { return 0; }
esp_err_t read_pico_ioe_sleep(bool off) { ioeParked = off; return 0; }
esp_err_t read_pico_ioe_wake() { ioeParked = false; return 0; }
esp_err_t read_pico_pmu_power_off() { return -1; }
esp_err_t read_pico_pmu_report_sleep() { return -1; }
esp_err_t read_pico_pmu_report_ready() { return 0; }

int main() {
  using namespace freeink::read_pico;
  physicalKey = true;
  assert(powerKeyPressed());
  now += 20000; keyTransferOk = false; physicalKey = false;
  assert(powerKeyPressed());
  now += 20000; keyTransferOk = true;
  assert(!powerKeyPressed());

  Battery battery{};
  pmu.qb_charge = PMU_CHARGE_FULL_INFERRED;
  pmu.qb_flags = 3; pmu.qb_mv = 4160; pmu.qb_soc = 1000;
  assert(batteryRead(battery) && battery.externalPower && !battery.charging && battery.socValid);
  assert(battery.fullInferred && battery.chargeKnown && battery.voltageValid);
  pmu.qb_charge=PMU_CHARGE_CHARGING;
  assert(batteryRead(battery) && battery.charging && battery.externalPower && !battery.fullInferred);
  pmu.qb_charge=255; pmu.qb_flags=0;
  assert(batteryRead(battery) && !battery.chargeKnown && !battery.socValid);
  pmu.status_ok=true; pmu.charge_state=PMU_CHARGE_NOT_CHARGING;
  assert(batteryRead(battery) && battery.chargeKnown && !battery.charging && !battery.externalPower);
  uint32_t seconds = 0;
  assert(!readClock(seconds));
  pmu.time_synced = true; pmu.unix_sec = 123456789;
  assert(readClock(seconds) && seconds == pmu.unix_sec);
  assert(writeClock(0x12345678) && payload[0] == 0x78 && payload[3] == 0x12);

  bool fired = true;
  assert(!readAlarm(fired) && !fired);
  pmu.alarm_ok = pmu.status_ok = true; pmu.wake_reason = 6;
  assert(readAlarm(fired) && fired && wokeByAlarm());
  assert(armAlarm(0) && readAlarm(fired) && !fired);
  assert(!armAlarm(9) && armAlarm(60) && readAlarm(fired) && !fired);
  pmu.alarm_mode = 0;
  assert(readAlarm(fired) && fired);
  assert(setIndicator(Indicator::White, 100, 256) && lastCommand == PMU_CMD_LED_SET);
  assert(payload[0] == 2 && payload[1] == 100 && payload[2] == 0 && payload[3] == 1);
  assert(releaseIndicator() && lastCommand == PMU_CMD_LED_OVERRIDE_CLEAR);

  assert(read_pico_accelerometer() && touchBegin() && touchSleep());
  assert(!suspend(false) && ioeParked && !sensorOn);
  resume();
  assert(!ioeParked && sensorOn && touchMode == CST836U_MODE_NORMAL);
  online = false;
  assert(!batteryRead(battery) && !armAlarm(60) && !writeClock(1));
}
