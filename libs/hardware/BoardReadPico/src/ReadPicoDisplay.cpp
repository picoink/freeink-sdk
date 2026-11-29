#include <E0470Waveform.h>
#include <EpdiyConfig.h>
#include <read_pico_board.h>

namespace freeink {
const EpdiyConfig& readPicoEpdiyConfig() {
  // EPDiy expresses bus_speed as the equivalent 8-bit transfer rate in MHz.
  static const EpdDisplay_t panel{
      .width = BoardConfig::READ_PICO.displayWidth,
      .height = BoardConfig::READ_PICO.displayHeight,
      .bus_width = 16,
      .bus_speed = 36,
      .default_waveform = &MY_WAVEFORM,
  };
  static const EpdiyConfig config = [] {
    my_waveform_init();
    return EpdiyConfig{
        .board = &epd_board_read_pico,
        .display = &panel,
        .waveform = my_waveform_fast(),
        .initOptions = static_cast<EpdInitOptions>(EPD_LUT_1K | EPD_FEED_QUEUE_64),
        .vcomMv = 0,  // The board reads its individual factory calibration from the PMU.
        .temperatureC = 25,
        .deferredRefresh = true,
        .fullRefreshWaveform = &MY_WAVEFORM,
        .railsReady = read_pico_rails_on,
        .railsIdleMs = kReadingRailsIdleMs,
    };
  }();
  return config;
}
}
