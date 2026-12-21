#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

// "Is the bar being held still?" over a sliding window of gyro samples, and
// the mean of that window, which is the gyro bias. Used for the mandatory bias
// capture in the countdown and for the stillness wait before a repeat take.
// The limits are kBiasMaxSpreadDps and kBiasMaxDriftDps.
class StillnessWindow {
 public:
  // Enough for kRearmStillMs at the IMU poll rate (125 Hz) with room to spare.
  static constexpr int kCapacity = 160;
  // The window counts as covered when its oldest sample is at least
  // windowMs - kCoverSlackMs old (samples arrive up to kMaxSampleGapMs apart).
  static constexpr uint32_t kCoverSlackMs = kMaxSampleGapMs + 10;
  static constexpr int kMinSamples = 8;

  void reset(uint32_t windowMs);
  void feed(float gx, float gy, float gz, uint32_t tMs);

  // True when the window is covered by samples with no gap over
  // kMaxSampleGapMs, no axis moved more than kBiasMaxSpreadDps, and no axis'
  // mean shifted more than kBiasMaxDriftDps between the two halves. Zero-mean
  // shake (hand tremor) passes; a bar being moved or still settling does not.
  bool still() const;
  // Mean gyro reading over the window: the bias, valid when still().
  core::Vec3 mean() const;
  // Largest per-axis (max - min) in the window.
  float spreadDps() const;
  // Largest per-axis |mean of the older half - mean of the newer half|.
  float driftDps() const;
  int count() const { return count_; }

 private:
  struct Entry {
    float gx;
    float gy;
    float gz;
    uint32_t tMs;
  };
  const Entry &entry(int index) const { return ring_[(head_ + index) % kCapacity]; }

  Entry ring_[kCapacity] = {};
  int head_ = 0;  // oldest entry
  int count_ = 0;
  uint32_t windowMs_ = kBiasWindowMs;
};

}  // namespace lab::lightbrush
