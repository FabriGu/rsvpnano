#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"

namespace lab::core {

// Tuning for one consumer. All times are real elapsed milliseconds.
struct ShakeConfig {
  float peakG = 0.9f;             // high-passed level that counts as a crossing
  uint8_t crossings = 3;          // alternating crossings needed to fire
  uint16_t minGapMs = 40;         // fastest allowed half-swing
  uint16_t maxGapMs = 200;        // slowest allowed half-swing
  uint16_t windowMs = 600;        // first to last crossing
  uint16_t refractoryMs = 1200;   // dead time after a detection
  uint16_t gravityTauMs = 300;    // gravity low-pass time constant
  float suspectG = 0.0f;          // early-warning level; 0 disables it
};

// How long suspect() stays true after the last sample above suspectG.
constexpr uint16_t kShakeSuspectHoldMs = 80;
// Largest per-sample pull on the gravity estimate, so one hard knock cannot
// drag "down" along with it.
constexpr float kShakeGravityInnovationClampG = 1.0f;
// A gap this long between samples means the filter state is stale: start over.
constexpr uint16_t kShakeStaleGapMs = 500;

// Detects a deliberate back-and-forth shake from accelerometer samples.
//
// The signal is the accelerometer minus a slow gravity estimate. The first
// sample above peakG latches that direction as the dominant axis; later samples
// are projected onto it. A shake is `crossings` entries into alternating
// +peak / -peak zones, each gap inside [minGapMs, maxGapMs], all inside
// windowMs. One knock, one tilt reversal, walking and jogging do not alternate
// fast enough or often enough to qualify. Crossing times are interpolated
// between samples, so a 40 ms hole in the stream (a display flush) does not
// push a gap outside its limits.
class ShakeDetector {
 public:
  ShakeDetector() = default;
  explicit ShakeDetector(const ShakeConfig &config) : config_(config) {}

  void configure(const ShakeConfig &config);
  void reset();

  // Feed one NEW sample (g units, sample time in ms). Returns true on the
  // sample that completes a shake. Samples with a timestamp that did not
  // advance are ignored.
  bool feed(float ax, float ay, float az, uint32_t tMs);

  // Time of the first crossing of the shake that last fired.
  uint32_t onsetMs() const { return onsetMs_; }

  // True while a shake may be starting: a crossing sequence is open, or a
  // sample exceeded suspectG within the last kShakeSuspectHoldMs.
  bool suspect(uint32_t nowMs) const;

  // Current gravity estimate (g).
  const Vec3 &gravity() const { return gravity_.value(); }

  // Largest high-passed magnitude seen on the last sample (g); for tuning UIs.
  float lastHighPassG() const { return lastHighPassG_; }

  const ShakeConfig &config() const { return config_; }

 private:
  void restartSequence(int sign, uint32_t tMs);
  uint32_t crossingTimeMs(float previous, float current, float threshold, uint32_t previousMs,
                          uint32_t currentMs) const;

  ShakeConfig config_;
  GravityFilter gravity_;
  Vec3 axis_;                  // latched dominant direction (unit vector)
  Vec3 previousHp_;            // high-passed value of the previous sample
  bool hasSample_ = false;
  bool sequenceOpen_ = false;
  int zone_ = 0;               // -1, 0, +1: which peak zone the projection is in
  int lastSign_ = 0;
  uint8_t count_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t firstCrossMs_ = 0;
  uint32_t lastCrossMs_ = 0;
  uint32_t onsetMs_ = 0;
  uint32_t refractoryUntilMs_ = 0;
  bool inRefractory_ = false;
  uint32_t lastSuspectMs_ = 0;
  bool suspectSeen_ = false;
  float lastHighPassG_ = 0.0f;
};

}  // namespace lab::core
