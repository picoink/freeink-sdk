#include <BoardConfig.h>
#if FREEINK_DEVICE_PICOINK_PRO
#include <E0470Reading.h>
#include <EpdiyConfig.h>
#include <E0470ScanTiming.h>
#include <PicoInkProTiming.h>
#include <epd_metrics.h>
extern "C" {
#include <output_lcd/lcd_driver.h>
}

namespace freeink {
namespace {
constexpr unsigned baselineUs = 16;
PicoInkProTimingStatus status{baselineUs};
LcdLineTiming_t savedLine{};
bool applied = false;

int selected() { return status.lineUs == baselineUs ? 0 : status.lineUs; }

EpdDrawError beginReadingScan(int lineUs, EpdiyHighlevelState& state, int temperature) {
  const auto* panel = epd_get_display();
  if (!epd_lcd_has_phase_buffer() || epd_lcd_get_pixel_clock_hz() != 20000000)
    return EPD_DRAW_LOOKUP_NOT_IMPLEMENTED;
  const auto timing = e0470_scan_timing(panel->width, panel->bus_width, panel->height + 17,
                                        20, lineUs, 134);
  const LcdLineTiming_t line{timing.line_start, timing.line_back_porch, timing.line_end,
                             timing.ckv_high_01us};
  const int cycles = epd_lcd_apply_line_timing(&line, &savedLine);
  applied = true;
  if (timing.line_us != lineUs || cycles != timing.line_clocks) return EPD_DRAW_INVALID_CROP;
  epd_lcd_set_phase_interval(timing.frame_us, epd_board_v7_rails_good);
  if (status.heldProfiles & (1u << lineUs)) return EPD_DRAW_SUCCESS;

  // Every transition has the neutral source code. This drives the same DMA
  // buffers, VSYNC completion, gate timing and rail checks as a reading scan.
  static const uint8_t neutral[24 * 64]{};
  static const EpdWaveformPhases phases{24, neutral, nullptr};
  static const EpdWaveformPhases* ranges[]{&phases};
  static const EpdWaveformMode mode{MODE_GL16, 1, ranges};
  static const EpdWaveformMode* modes[]{&mode};
  static const EpdWaveformTempInterval range{-128, 127};
  static const EpdWaveform hold{1, 1, modes, &range};
  const auto area = epd_full_screen();
  const auto packing = static_cast<EpdDrawMode>(MODE_GL16 | MODE_PACKING_1PPB_DIFFERENCE);
  auto err = epd_draw_base(area, state.difference_fb, area, packing, temperature,
                           nullptr, nullptr, &hold);
  const auto probe = epd_metrics_get();
  status.lastProbeUs = probe.scan_us;
  status.lastProbePhases = probe.completed;
  if (err == EPD_DRAW_SUCCESS && (probe.completed != 24 || probe.faults))
    err = EPD_DRAW_EMPTY_LINE_QUEUE;
  if (err == EPD_DRAW_SUCCESS) {
    status.heldProfiles |= 1u << lineUs;
    epd_metrics_reset(); // Keep the hold separate from the first real pattern.
  }
  status.lastError = err;
  return err;
}

void endReadingScan(int lineUs, bool success) {
  if (applied) {
    epd_lcd_set_phase_interval(0, nullptr);
    epd_lcd_apply_line_timing(&savedLine, nullptr);
    applied = false;
  }
  if (!success) {
    status.failedProfiles |= 1u << lineUs;
    status.lineUs = baselineUs;
  }
}

const ReadingScanTiming readingTiming{selected, beginReadingScan, endReadingScan};
}

bool picoInkProSelectLine(unsigned lineUs) {
  if (lineUs != baselineUs && lineUs != 14 && lineUs != 12 && lineUs != 10 && lineUs != 9)
    return false;
  if (status.failedProfiles & (1u << lineUs)) return false;
  status.lineUs = lineUs;
  return true;
}

PicoInkProTimingStatus picoInkProTimingStatus() { return status; }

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
                       epd_board_v7_rails_good, kReadingRailsIdleMs, &readingTiming};
  }();
  return config;
}
}
#endif
