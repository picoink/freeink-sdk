#include <BoardConfig.h>

using namespace BoardConfig;
static_assert(FREEINK_MCU_S31 && FREEINK_DRIVER_EPDIY);
static_assert(FREEINK_CAP_TOUCH && FREEINK_TOUCH_FT5X06 && !FREEINK_CAP_FRONTLIGHT && !FREEINK_CAP_USB_MSC);
static_assert(DEFAULT_DEVICE.board == Board::PicoInkPro);
static_assert(DEFAULT_DEVICE.displayWidth == 1216 && DEFAULT_DEVICE.displayHeight == 684);
static_assert(DEFAULT_DEVICE.sd.cs == -1 && DEFAULT_DEVICE.sdmmc.busWidth == 0);
static_assert(DEFAULT_DEVICE.touch.i2cAddress == 0x38 && DEFAULT_DEVICE.touch.sda == 46 && DEFAULT_DEVICE.touch.scl == 47);
static_assert(DEFAULT_DEVICE.touch.irq == 44 && DEFAULT_DEVICE.touch.reset == 43 && DEFAULT_DEVICE.touch.powerEnable == 42);
static_assert(DEFAULT_DEVICE.touch.swapXY && DEFAULT_DEVICE.touch.flipY && !DEFAULT_DEVICE.touch.flipX);
int main() {}
