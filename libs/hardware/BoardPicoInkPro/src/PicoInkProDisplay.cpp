#include <BoardConfig.h>
#if FREEINK_DEVICE_PICOINK_PRO
#include <E0470Reading.h>
#include <EpdiyConfig.h>

namespace freeink {
const EpdiyConfig& picoInkProEpdiyConfig() {
  static const EpdDisplay_t panel{
      .width = BoardConfig::PICOINK_PRO.displayWidth,
      .height = BoardConfig::PICOINK_PRO.displayHeight,
      .bus_width = 16,
      .bus_speed = 20,
      .default_waveform = &MY_WAVEFORM,
  };
  static const EpdiyConfig config = [] {
    my_waveform_init();
    return EpdiyConfig{&epd_board_v7, &panel, my_waveform_fast(), EPD_LUT_4K,
                       1200, 20, true, &MY_WAVEFORM, MODE_GC16, e0470ReadingGl4(),
                       epd_board_v7_rails_good, kReadingRailsIdleMs};
  }();
  return config;
}
}
#endif
