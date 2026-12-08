#include <BoardConfig.h>

#if FREEINK_DEVICE_PICOINK_PRO && FREEINK_TOUCH_FT5X06
#include <PicoInkProBus.h>
#include <PicoInkProTouch.h>
#include <esp_rom_sys.h>

namespace freeink::picoink_pro {
namespace {
i2c_master_dev_handle_t device = nullptr;
constexpr int timeoutMs = 15;
}

bool touchRead(uint8_t reg, uint8_t* data, size_t size) {
  return device && i2c_master_transmit_receive(device, &reg, 1, data, size, timeoutMs) == ESP_OK;
}

void touchStop() {
  const auto& t = BoardConfig::PICOINK_PRO.touch;
  digitalWrite(t.reset, LOW);
  digitalWrite(t.powerEnable, LOW);  // Disable the TXS0104E after asserting reset.
  if (device) {
    i2c_master_bus_rm_device(device);
    device = nullptr;
  }
}

bool touchBegin() {
  if (device) return true;
  const auto& t = BoardConfig::PICOINK_PRO.touch;
  const auto bus = picoInkProBus();
  pinMode(t.irq, INPUT);
  pinMode(t.reset, OUTPUT);
  digitalWrite(t.reset, LOW);
  pinMode(t.powerEnable, OUTPUT);
  digitalWrite(t.powerEnable, HIGH);
  delay(12);
  digitalWrite(t.reset, HIGH);
  delay(250);
  i2c_device_config_t config{};
  config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  config.device_address = t.i2cAddress;
  config.scl_speed_hz = 100000;
  uint8_t id = 0;
  if (i2c_master_probe(bus, t.i2cAddress, timeoutMs) == ESP_OK &&
      i2c_master_bus_add_device(bus, &config, &device) == ESP_OK &&
      touchRead(0xA3, &id, 1) && id == 0x54) {
    esp_rom_printf("[touch] PicoInk Pro FT5446U ready addr=0x%02X id=0x%02X\r\n", t.i2cAddress, id);
    return true;
  }
  touchStop();
  esp_rom_printf("[touch] PicoInk Pro FT5446U unavailable (id=0x%02X)\r\n", id);
  return false;
}
}  // namespace freeink::picoink_pro
#endif
