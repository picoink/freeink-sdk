#include <ReadPicoHardware.h>
#include <read_pico_board.h>
#include <read_pico_buzzer.h>
#include <read_pico_pmu.h>
#include <cst836u.h>
#include <mutex>
#include <esp_timer.h>

namespace {
cst836u_handle_t touch;
sc7a20h_handle_t accelerometer;
}
extern "C" cst836u_handle_t read_pico_touch(void) { return touch; }
extern "C" sc7a20h_handle_t read_pico_accelerometer(void) {
  read_pico_peripherals_begin();
  if (!accelerometer) {
    sc7a20h_config_t config = SC7A20H_DEVICE_CONFIG_DEFAULT();
    config.int1_gpio = GPIO_NUM_1;
    if (sc7a20h_init(read_pico_i2c_bus(), &config, &accelerometer) != ESP_OK) return nullptr;
  }
  return accelerometer;
}

namespace freeink::read_pico {
namespace {
std::mutex pmuLock;
bool restoreAccelerometer;
bool checkBootAlarm = true;
bool oneShotArmed;
bool command(uint16_t code, const uint8_t* data = nullptr, size_t size = 0) {
  return read_pico_pmu_ready() && read_pico_pmu_cmd(code, data, size) == ESP_OK &&
         read_pico_pmu_get()->last_op_status == PMU_STATUS_OK;
}
}

bool touchBegin() {
  read_pico_peripherals_begin();
  if (touch) return cst836u_get_mode(touch) == CST836U_MODE_NORMAL || cst836u_wake(touch) == ESP_OK;
  cst836u_config_t config = CST836U_CONFIG_DEFAULT();
  config.int_gpio = gpio_num_t(READ_PICO_TP_INT_GPIO);
  config.reset_fn = read_pico_touch_reset;
  return cst836u_init(read_pico_i2c_bus(), &config, &touch) == ESP_OK;
}
bool touchRead(Point (&points)[2], uint8_t& count) {
  cst836u_touch_t frame;
  count = 0;
  if (cst836u_read(touch, &frame) != ESP_OK) return false;
  for (const auto& p : frame.points)
    if (p.active && count < frame.count) points[count++] = {p.id, p.x, p.y};
  return true;
}
bool touchSleep() {
  return !touch || cst836u_get_mode(touch) == CST836U_MODE_DEEPSLEEP ||
         cst836u_set_mode(touch, CST836U_MODE_DEEPSLEEP) == ESP_OK;
}
bool powerKeyPressed() {
  std::lock_guard guard(pmuLock);
  static int64_t sampledAt = -20000;
  static bool pressed = false;
  const int64_t now = esp_timer_get_time();
  if (now - sampledAt >= 20000) {
    sampledAt = now;
    // A failed transfer carries no key edge. The next valid report updates it.
    read_pico_pmu_read_key(&pressed);
  }
  return pressed;
}
bool batteryRead(Battery& out) {
  std::lock_guard guard(pmuLock);
  if (!read_pico_pmu_ready() || read_pico_pmu_poll() != ESP_OK) return false;
  const auto& s = *read_pico_pmu_get();
  auto charge = s.qb_charge;
  if ((charge < PMU_CHARGE_NOT_CHARGING || charge > PMU_CHARGE_FULL_INFERRED) && s.status_ok)
    charge = s.charge_state;
  const bool known = charge >= PMU_CHARGE_NOT_CHARGING && charge <= PMU_CHARGE_FULL_INFERRED;
  const bool statusBattery = s.status_ok && (s.flags & PMU_STATUS_BATTERY_VALID);
  out.mv = s.qb_flags & 1 ? s.qb_mv : s.battery_mv;
  out.permille = s.qb_flags & 2 ? s.qb_soc : s.soc_permille;
  out.voltageValid = (s.qb_flags & 1) || statusBattery;
  out.socValid = ((s.qb_flags & 2) || statusBattery) && out.permille <= 1000;
  out.chargeKnown = known;
  out.charging = charge == PMU_CHARGE_CHARGING;
  out.fullInferred = charge == PMU_CHARGE_FULL_INFERRED;
  out.externalPower = out.charging || out.fullInferred;
  return true;
}
bool setIndicator(Indicator color, uint8_t brightness, uint16_t fadeMs) {
  std::lock_guard guard(pmuLock);
  const uint8_t data[] = {uint8_t(color), brightness, uint8_t(fadeMs), uint8_t(fadeMs >> 8)};
  return command(PMU_CMD_LED_SET, data, sizeof data);
}
bool releaseIndicator() {
  std::lock_guard guard(pmuLock);
  return command(PMU_CMD_LED_OVERRIDE_CLEAR);
}
bool clockReady() { return read_pico_pmu_ready(); }
bool wokeByAlarm() {
  std::lock_guard guard(pmuLock);
  const auto& status = *read_pico_pmu_get();
  return status.status_ok && status.wake_reason == 6;
}
bool readAlarm(bool& fired) {
  std::lock_guard guard(pmuLock);
  fired = false;
  if (!command(PMU_CMD_ALARM_GET)) return false;
  const auto& state = *read_pico_pmu_get();
  if (!state.alarm_ok || (checkBootAlarm && !state.status_ok)) return false;
  fired = (checkBootAlarm && state.wake_reason == 6) || (oneShotArmed && state.alarm_mode == 0);
  return true;
}
bool readClock(uint32_t& seconds) {
  std::lock_guard guard(pmuLock);
  if (!command(PMU_CMD_TIME_GET) || !read_pico_pmu_get()->time_synced) return false;
  seconds = read_pico_pmu_get()->unix_sec;
  return true;
}
bool writeClock(uint32_t seconds) {
  std::lock_guard guard(pmuLock);
  const uint8_t data[] = {uint8_t(seconds), uint8_t(seconds >> 8), uint8_t(seconds >> 16), uint8_t(seconds >> 24)};
  return command(PMU_CMD_TIME_SYNC, data, sizeof data);
}
bool armAlarm(uint32_t seconds) {
  std::lock_guard guard(pmuLock);
  if (seconds && (seconds < 10 || seconds > 31u * 86400)) return false;
  const uint8_t data[] = {uint8_t(seconds != 0), uint8_t(seconds), uint8_t(seconds >> 8),
                          uint8_t(seconds >> 16), uint8_t(seconds >> 24)};
  if (!command(PMU_CMD_ALARM_SET, data, sizeof data) || !command(PMU_CMD_ALARM_GET) ||
      !read_pico_pmu_get()->alarm_ok || read_pico_pmu_get()->alarm_mode != data[0]) return false;
  checkBootAlarm = false;
  oneShotArmed = seconds != 0;
  return true;
}
bool suspend(bool off) {
  std::lock_guard guard(pmuLock);
  restoreAccelerometer = accelerometer && sc7a20h_powered(accelerometer);
  if (!read_pico_pmu_ready() || !touchSleep() || read_pico_buzzer_score_stop() != ESP_OK ||
      (restoreAccelerometer && sc7a20h_power_down(accelerometer) != ESP_OK) ||
      read_pico_ioe_sleep(true) != ESP_OK) return false;
  return (off ? read_pico_pmu_power_off() : read_pico_pmu_report_sleep()) == ESP_OK;
}
void resume() {
  std::lock_guard guard(pmuLock);
  read_pico_ioe_wake();
  read_pico_pmu_report_ready();
  if (touch && cst836u_get_mode(touch) == CST836U_MODE_DEEPSLEEP) cst836u_wake(touch);
  if (restoreAccelerometer) sc7a20h_power_up(accelerometer);
  restoreAccelerometer = false;
}
}
