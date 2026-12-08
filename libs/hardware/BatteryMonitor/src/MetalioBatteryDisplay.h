#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

// Metalio E-Ink4 Plus display policy. Thresholds and the discharge curve are
// from the vendor's metalio-e-ink4-plus/config.h (revision 4b607a1).
class MetalioBatteryDisplay {
 public:
  static constexpr int16_t currentDeadbandMa = 5;

  bool update(uint32_t now, uint16_t mv, int16_t ma, bool valid, uint16_t& percent) {
    if (!valid || (displayed_ < 0 && now < 3000)) {
      holdingFull_ = false;
      return false;
    }

    const int direction = ma > currentDeadbandMa ? 1 : ma < -currentDeadbandMa ? -1 : 0;
    const bool charging = direction > 0;
    if (now - lastSample_ > 2 * sampleMs) holdingFull_ = false;
    lastSample_ = now;
    if (mv < 4280) full_ = false;
    if (mv < 4300) {
      holdingFull_ = false;
    } else if (!holdingFull_) {
      holdingFull_ = true;
      aboveSince_ = now;
    } else if (now - aboveSince_ >= stepMs) {
      full_ = true;
    }

    // Re-prime when switching between the charge and discharge curves. Calls
    // from legacy getters between scheduled samples must not speed up the filter.
    if (displayed_ < 0 || charging != (direction_ > 0)) {
      const auto value = fromVoltage(mv, charging);
      window_.fill(value);
      sum_ = value * window_.size();
      lastFilter_ = now;
    } else if (now - lastFilter_ >= sampleMs) {
      sum_ -= window_[next_];
      window_[next_] = fromVoltage(mv, charging);
      sum_ += window_[next_];
      next_ = (next_ + 1) % window_.size();
      lastFilter_ = now;
    }
    const int filtered = sum_ / (window_.size() * 10);
    const int target = full_ ? 100 : std::min(95, filtered / 5 * 5);
    if (displayed_ < 0) {
      displayed_ = target;
      lastStep_ = now;
    } else if (direction != direction_) {
      lastStep_ = now;
    } else if (now - lastStep_ >= stepMs) {
      if ((charging || full_) && target > displayed_) {
        displayed_ += 5;
        lastStep_ = now;
      } else if (!charging && !full_ && target < displayed_) {
        displayed_ -= 5;
        lastStep_ = now;
      }
    }
    // A change in direction or a slow moving average must not mask renewed
    // charging once voltage has crossed the full-exit threshold.
    if (!full_ && displayed_ == 100) displayed_ = 95;
    direction_ = direction;
    percent = static_cast<uint16_t>(displayed_);
    return true;
  }

 private:
  // Tenths of a percent keep interpolation precision across the filter window.
  static uint16_t fromVoltage(uint16_t mv, bool charging) {
    constexpr uint16_t discharge[] = {3300, 3481, 3565, 3624, 3663, 3702, 3757, 3828, 3919, 4021, 4211};
    if (mv <= discharge[0]) return 0;
    if (charging) return std::min(1000, int(mv - 3300));
    for (unsigned i = 1; i < 11; ++i) {
      if (mv <= discharge[i])
        return (i - 1) * 100 + (mv - discharge[i - 1]) * 100 / (discharge[i] - discharge[i - 1]);
    }
    return 1000;
  }

  static constexpr uint32_t sampleMs = 2000;  // PicoInk's hardware sampling period
  static constexpr uint32_t stepMs = 30000;
  std::array<uint16_t, 60000 / sampleMs> window_{};
  uint32_t sum_ = 0, next_ = 0, lastFilter_ = 0, lastSample_ = 0, lastStep_ = 0, aboveSince_ = 0;
  int displayed_ = -1, direction_ = 0;
  bool holdingFull_ = false, full_ = false;
};
