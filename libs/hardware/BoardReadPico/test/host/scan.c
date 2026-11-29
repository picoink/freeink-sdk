#include "epdiy.h"
#include "read_pico_epd_timing.h"
#include <assert.h>

static EpdDisplay_t panel = {.width = 1216, .height = 684, .bus_width = 16};
static LcdEpdConfig_t lcd;
static LcdLineTiming_t line;
static int prefill, clock_mhz;
const EpdDisplay_t* epd_get_display(void) { return &panel; }
void epd_lcd_init(const LcdEpdConfig_t* config, int width, int height) {
    assert(width == panel.width && height == panel.height);
    lcd = *config;
}
void epd_lcd_set_line_timing(const LcdLineTiming_t* timing) { line = *timing; }
void epd_set_lcd_pixel_clock_MHz(int mhz) { clock_mhz = mhz; }
void epd_lcd_set_prefill_lines(int lines) { prefill = lines; }

int main(void) {
    const int candidates[] = {14, 12, 10, 9};
    for (unsigned i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        E0470ScanTiming scan = e0470_scan_timing(1216, 16, 701, 20, candidates[i], 134);
        assert(scan.line_us == candidates[i] && scan.line_data == 152);
        assert(scan.line_start == 6 && scan.line_back_porch == 16 && scan.line_end >= 4);
        assert(scan.line_end + 174 == 20 * scan.line_us);
        assert(scan.ckv_high_01us == candidates[i] * 10 - 12);
    }
    read_pico_epd_scan_t full, fast;
    for (int mhz = 12; mhz <= 24; ++mhz) {
        read_pico_epd_scan(mhz, READ_PICO_EPD_SCAN_FULL, &full);
        read_pico_epd_scan(mhz, READ_PICO_EPD_SCAN_FAST, &fast);
        assert(full.line_data == 152 && full.px_per_clk == 8);
        assert(full.frame_lines == 701 && full.frame_us == 16 * 701);
        assert(fast.line_us <= full.line_us && fast.line_end >= 4);
        assert(fast.line_clocks == fast.line_start + fast.line_back_porch + 152 + fast.line_end);
        assert(full.line_us * 10 - full.ckv_high_01us >= 12);
        assert(fast.line_us * 10 - fast.ckv_high_01us >= 12);
    }
    read_pico_epd_scan(18, READ_PICO_EPD_SCAN_FULL, &full);
    lcd_bus_config_t bus = {0};
    read_pico_epd_init_lcd(&bus, 16, panel.width, panel.height, &full);
    assert(lcd.pixel_clock == 18000000 && lcd.line_end == full.line_end && prefill == 32);
    read_pico_epd_use_scan(READ_PICO_EPD_SCAN_FAST);
    assert(prefill == 64 && line.line_end < full.line_end && clock_mhz == 18);
    read_pico_epd_init_lcd(&bus, 16, panel.width, panel.height, &full);
    read_pico_epd_use_scan(READ_PICO_EPD_SCAN_FAST);
    assert(prefill == 64);
    panel.bus_width = 8;
    read_pico_epd_scan(18, READ_PICO_EPD_SCAN_FULL, &full);
    assert(full.line_data == 304 && full.px_per_clk == 4);
}
