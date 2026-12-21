#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

using core::Vec3;

enum class SweepState : uint8_t {
  Idle,        // begin*() not called yet
  Waiting,     // READY: armed, waiting for the sweep to start
  Painting,
  Completed,   // the last column was shown
  Stalled,     // the sweep stopped after kStallMinProgress: a finished, short pass
  TimedOut,    // READY for kArmTimeoutMs with no sweep
  FalseStart,  // started, then stopped before kStallMinProgress: arm again
};

struct SweepParams {
  int columns = 0;                    // N, at least 1
  float sweepDeg = kSweepDegMin;      // S; clamped to kSweepDegMin..kSweepDegMax
  // IMU read to light on the panel: the lead is rate x latency.
  uint16_t latencyMs = kLatencyStepsMs[kLatencyDefaultIndex];
  // +1 or -1: only a sweep that turns this way starts a pass (repeat takes,
  // so the return swing cannot start one). 0: either way.
  int requiredDirection = 0;
};

// What the slit should show right now.
struct SlitCommand {
  bool lit = false;
  int column = 0;  // tracker column 0..N-1 in sweep order; 0 when dark

  bool operator==(const SlitCommand &other) const { return lit == other.lit && column == other.column; }
  bool operator!=(const SlitCommand &other) const { return !(*this == other); }
};

struct SweepStats {
  // Start of painting to the last forward movement: the time a stopped bar
  // spent being recognised as stopped (kStallMs) is not part of the sweep.
  uint32_t durationMs = 0;
  float sweptDeg = 0.0f;    // gyro pace only
  int columnsShown = 0;     // distinct columns that were actually on the slit
  int columnsPassed = 0;    // columns the sweep went over, shown or not
  int columns = 0;
  int direction = 0;        // latched sweep direction, 0 if never latched
  bool timed = false;
};

// What the last pass says to do differently.
enum class SweepHint : uint8_t {
  None,
  Slower,  // went over columns faster than the display could show them
  Wider,   // stopped short of the set sweep angle
};

inline SweepHint sweepHint(const SweepStats &stats) {
  if (stats.timed) {
    return SweepHint::None;  // the clock sets both the speed and the end
  }
  if (static_cast<float>(stats.columnsShown) < kGoodCoverage * static_cast<float>(stats.columnsPassed)) {
    return SweepHint::Slower;
  }
  if (static_cast<float>(stats.columnsPassed) < kGoodCoverage * static_cast<float>(stats.columns)) {
    return SweepHint::Wider;
  }
  return SweepHint::None;
}

// Turns gyro samples into "which column is the slit over". One pass per
// begin*() call. All times are micros() values; differences are wrap-safe.
//
//   yawRate = dot(gyro - bias, gravityUnit): the rotation about the vertical,
//   whatever way the chip is mounted. Only its integral in the latched
//   direction is used, so the gyro's handedness cannot mirror the picture.
class SweepTracker {
 public:
  // Gyro pace. `biasDps` and `gravityUnit` come from the countdown and are
  // required: there is no zero-bias fallback. `readyUs` is when READY began;
  // kArmTimeoutMs counts from it. Waiting again after a false start passes the
  // ORIGINAL value, so a twitching bar cannot keep itself armed for ever.
  void beginGyro(const SweepParams &params, const Vec3 &biasDps, const Vec3 &gravityUnit, uint32_t readyUs);
  // Timed pace: painting at once, but the slit stays dark for kTimedLeadInMs;
  // then column = floor(elapsed / duration * N), elapsed from the lead-in end.
  void beginTimed(const SweepParams &params, uint32_t durationMs, uint32_t nowUs);
  // Gyro pace after a false start: waiting again with the same parameters,
  // bias, gravity and READY time.
  void restartWaiting() { beginGyro(params_, bias_, gravity_, beginUs_); }

  // One gyro sample (dps) with its micros() timestamp. Ignored in timed pace.
  void feedGyro(float gx, float gy, float gz, uint32_t tUs);
  // Every loop: timeouts, and the column of a timed pass.
  void tick(uint32_t nowUs);

  // The column for the current angle. Never queued: a column that was not
  // shown before the angle moved on is skipped.
  SlitCommand command() const;
  // Tell the tracker what was really drawn (coverage, and the high-water mark
  // behind which nothing is repainted).
  void noteShown(const SlitCommand &shown);

  SweepState state() const { return state_; }
  bool waiting() const { return state_ == SweepState::Waiting; }
  bool painting() const { return state_ == SweepState::Painting; }
  bool finished() const {
    return state_ != SweepState::Idle && state_ != SweepState::Waiting && state_ != SweepState::Painting;
  }
  // A pass that put light in the photo.
  bool painted() const { return state_ == SweepState::Completed || state_ == SweepState::Stalled; }

  // Gyro pace, waiting: a sweep fast enough, and the required way, is being
  // timed for kStartHoldMs. Exactly the rule that starts a pass, so motion
  // the wrong way (the carry-back before a repeat take) never counts.
  bool startCandidate() const { return state_ == SweepState::Waiting && candidateActive_; }
  // Timed pace: still in the dark lead-in, with more than
  // kTimedBacklightLeadMs before column 0 lights.
  bool darkLeadIn(uint32_t nowUs) const {
    return timed_ && state_ == SweepState::Painting &&
           static_cast<int32_t>(startUs_ - nowUs) > static_cast<int32_t>(kTimedBacklightLeadMs * 1000u);
  }
  float yawRateDps() const { return yawRate_; }
  float yawDeg() const { return yaw_; }             // signed, since painting started
  // The pass's direction: the sign of the sweep that started it (or the one
  // required), from the moment painting starts. 0 in timed pace.
  int direction() const { return direction_; }
  float progress() const;                           // 0..1 of the columns shown so far
  SweepStats stats() const;

 private:
  void resetPass(const SweepParams &params, uint32_t nowUs);
  void startPainting(uint32_t tUs, float rate);
  void finish(SweepState state, uint32_t tUs);
  float leadSeconds() const { return static_cast<float>(params_.latencyMs) / 1000.0f; }

  SweepParams params_;
  SweepState state_ = SweepState::Idle;
  bool timed_ = false;
  bool leadIn_ = false;  // timed: still dark before column 0
  uint32_t durationUs_ = 0;
  Vec3 bias_;
  Vec3 gravity_;

  uint32_t beginUs_ = 0;
  uint32_t startUs_ = 0;
  uint32_t endUs_ = 0;
  uint32_t lastAdvanceUs_ = 0;  // when the sweep last reached a new furthest angle
  uint32_t lastSampleUs_ = 0;
  bool hasSample_ = false;

  bool candidateActive_ = false;
  int candidateSign_ = 1;
  uint32_t candidateSinceUs_ = 0;

  float yawRate_ = 0.0f;
  float forwardRate_ = 0.0f;
  float yaw_ = 0.0f;
  float leadAtStart_ = 0.0f;
  float used_ = 0.0f;
  float maxUsed_ = 0.0f;
  int direction_ = 0;
  int column_ = 0;

  bool behind_ = false;         // further back than kBacktrackToleranceDeg
  float stallMarkYaw_ = 0.0f;   // where the bar was when it last moved kStallMoveDeg
  uint32_t stallMarkUs_ = 0;

  int shownMax_ = -1;
  int shownCount_ = 0;
  uint32_t shownBits_[(kMaxStripColumns + 31) / 32] = {};
};

}  // namespace lab::lightbrush
