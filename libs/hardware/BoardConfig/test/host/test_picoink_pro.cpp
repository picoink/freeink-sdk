#include <BoardConfig.h>

using namespace BoardConfig;
static_assert(FREEINK_MCU_S31 && FREEINK_DRIVER_EPDIY);
static_assert(!FREEINK_CAP_TOUCH && !FREEINK_CAP_FRONTLIGHT && !FREEINK_CAP_USB_MSC);
static_assert(DEFAULT_DEVICE.board == Board::PicoInkPro);
static_assert(DEFAULT_DEVICE.displayWidth == 1216 && DEFAULT_DEVICE.displayHeight == 684);
static_assert(DEFAULT_DEVICE.sd.cs == -1 && DEFAULT_DEVICE.sdmmc.busWidth == 0);
int main() {}
