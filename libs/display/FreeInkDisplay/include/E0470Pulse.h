// SPDX-License-Identifier: Apache-2.0
// MindReset continuous DU resets a reversing pixel to a full drive in its new direction.
#pragma once
#include <stdint.h>
#define CONTINUOUS_DARK_PHASES 6
#define CONTINUOUS_LIGHT_PHASES 6
static inline int8_t e0470_remaining_after_scan(int8_t pulses) {
    return pulses > 0 ? pulses - 1 : pulses < 0 ? pulses + 1 : 0;
}
static inline uint8_t e0470_pulse_difference(int8_t pulses) {
    return pulses > 0 ? 0x0F : pulses < 0 ? 0xF0 : 0x88;
}
