/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * E0470 source and gate timings, shared by the Read Pico and PicoInk Pro.
 */
#pragma once

typedef struct {
    int pclk_mhz;         ///< f
    int px_per_clk;       ///< p，由总线位宽与 2bit/像素得出 / p from bus width and 2 bits/pixel
    int line_start;       ///< L_SL，喂 le_high_time / L_SL → le_high_time
    int line_back_porch;  ///< L_BL，喂 line_front_porch / L_BL → line_front_porch
    int line_data;        ///< L_DL = H / p
    int line_end;         ///< L_EL，凑行长的余量，必须写进 LCD / L_EL slack; must be written to the LCD
    int line_clocks;      ///< H_all
    int line_us;          ///< T_line
    int frame_lines;      ///< V_all
    int frame_us;         ///< T_frame
    int frame_hz_x100;    ///< ν×100，避免为了两位小数引入浮点 / ν×100, no float for two decimals
    int ckv_high_01us;    ///< T(L_GON)，单位 0.1µs / T(L_GON) in 0.1 µs
} E0470ScanTiming;

static inline E0470ScanTiming e0470_scan_timing(int width, int bus_width, int frame_lines,
                                               int mhz, int target_line_us, int gate_high_01us) {
    E0470ScanTiming scan = {0};
    scan.pclk_mhz = mhz;
    scan.px_per_clk = bus_width / 2;
    scan.line_data = width / scan.px_per_clk;
    scan.line_start = (300 * mhz + 999) / 1000;
    scan.line_back_porch = (800 * mhz + 999) / 1000;
    const int data_end = scan.line_start + scan.line_back_porch + scan.line_data;
    const int min_us = (data_end + 4 + mhz - 1) / mhz;
    scan.line_us = target_line_us > min_us ? target_line_us : min_us;
    scan.line_clocks = scan.line_us * mhz;
    scan.line_end = scan.line_clocks - data_end;
    scan.frame_lines = frame_lines;
    scan.frame_us = frame_lines * scan.line_us;
    scan.frame_hz_x100 = 100000000 / scan.frame_us;

    const int data_end_01us = (data_end * 10 + mhz - 1) / mhz;
    int high = gate_high_01us > data_end_01us ? gate_high_01us : data_end_01us;
    const int latest_close = scan.line_us * 10 - 12; // leave at least 1.2 us low
    if (high > latest_close) high = latest_close;
    scan.ckv_high_01us = high < 12 ? 12 : high;
    return scan;
}
