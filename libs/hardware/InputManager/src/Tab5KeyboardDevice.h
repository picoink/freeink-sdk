#pragma once
#include <PicoInkProBus.h>
#include "Tab5Keyboard.h"

namespace freeink {
class Tab5KeyboardDevice {
 public:
  bool available() {
    auto bus = picoInkProBus();
    if (i2c_master_probe(bus, 0x6d, timeoutMs) != ESP_OK) return false;
    if (device_) return true;
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = 0x6d;
    config.scl_speed_hz = 100000;
    return i2c_master_bus_add_device(bus, &config, &device_) == ESP_OK;
  }
  bool read(uint8_t reg, uint8_t& value) {
    return i2c_master_transmit_receive(device_, &reg, 1, &value, 1, timeoutMs) == ESP_OK;
  }
  bool write(uint8_t reg, uint8_t value) {
    const uint8_t data[]{reg, value};
    return i2c_master_transmit(device_, data, sizeof(data), timeoutMs) == ESP_OK;
  }
  void stop() {
    if (device_) i2c_master_bus_rm_device(device_);
    device_ = nullptr;
    keyboard = {};
  }
  Tab5Keyboard keyboard;
 private:
  static constexpr int timeoutMs = 10;
  i2c_master_dev_handle_t device_ = nullptr;
};
}
