#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

struct KnockConfig {
  uint32_t standStillMs = kStandStillMs;
  float standStillToleranceG = kStandStillToleranceG;
  float peakG = kKnockPeakG;
  uint32_t maxWidthMs = kKnockMaxWidthMs;
  uint32_t gapMinMs = kKnockGapMinMs;
  uint32_t gapMaxMs = kKnockGapMaxMs;
  float quietG = kKnockQuietG;
  uint32_t quietMs = kKnockQuietMs;
  uint32_t gravityTauMs = kKnockGravityTauMs;
  float gravityClampG = kKnockGravityClampG;
  uint32_t refractoryMs = kKnockRefractoryMs;
  uint32_t staleGapMs = kKnockStaleGapMs;
};

// Detects a deliberate double knock on a bar that is standing still (on a
// stand or a desk), where a shake is not possible.
//
// The signal is the size of the accelerometer reading minus a slow gravity
// estimate. A knock is a short burst: it rises above peakG and is back under
// quietG within maxWidthMs. A double knock is two of them, gapMinMs to
// gapMaxMs apart (start to start), with nothing else going on: quiet for
// quietMs before the first, quiet between them, quiet for quietMs after the
// second. One knock, three knocks, a shake, a set-down bump and anything that
// happens while the bar is being moved (gravity not steady for standStillMs)
// are not a double knock.
class KnockDetector {
 public:
  KnockDetector() = default;
  explicit KnockDetector(const KnockConfig &config) : config_(config) {}

  void configure(const KnockConfig &config);
  void reset();

  // Feed one NEW sample (g units, sample time in ms). Returns true on the
  // sample that completes a double knock, quietMs after the second knock.
  bool feed(float ax, float ay, float az, uint32_t tMs);

  // Start of the first knock of the pair that last fired.
  uint32_t onsetMs() const { return onsetMs_; }
  // The bar has been still for standStillMs (as of the last sample).
  bool still() const { return still_; }
  float lastHighPassG() const { return lastHighPassG_; }

 private:
  enum class State : uint8_t { Idle, FirstKnock, Between, SecondKnock, After };

  void restart(uint32_t tMs);
  void abandon();

  KnockConfig config_;
  core::GravityFilter gravity_;
  core::Vec3 stillReference_;
  State state_ = State::Idle;
  bool hasSample_ = false;
  bool still_ = false;
  bool quietRun_ = false;       // Idle: the signal has been quiet since quietSinceMs_
  bool inRefractory_ = false;
  uint32_t lastSampleMs_ = 0;
  uint32_t stillSinceMs_ = 0;
  uint32_t quietSinceMs_ = 0;
  uint32_t firstStartMs_ = 0;
  uint32_t knockStartMs_ = 0;   // start of the knock in progress
  uint32_t lastActiveMs_ = 0;   // last sample that was not quiet
  uint32_t refractoryUntilMs_ = 0;
  uint32_t onsetMs_ = 0;
  float lastHighPassG_ = 0.0f;
};

}  // namespace lab::keepsake
