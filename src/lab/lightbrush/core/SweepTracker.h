#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

using core::Vec3;

// "Is the bar being held still?" over a sliding window of gyro samples, and
// the mean of that window, which is the gyro bias. Used for the mandatory bias
// capture in the countdown and for the stillness wait before a repeat take.
class StillnessWindow {
 public:
  // Enough for kRearmStillMs at the IMU poll rate (125 Hz) with room to spare.
  static constexpr int kCapacity = 160;
  // The window counts as covered when its oldest sample is at least
  // windowMs - kCoverSlackMs old (samples arrive up to kMaxSampleGapMs apart).
  static constexpr uint32_t kCoverSlackMs = kMaxSampleGapMs + 10;
  static constexpr int kMinSamples = 8;

  void reset(uint32_t windowMs, float maxSpreadDps = kBiasMaxSpreadDps, float maxDriftDps = kBiasMaxDriftDps);
  void feed(float gx, float gy, float gz, uint32_t tMs);

  // True when the window is covered by samples with no gap over
  // kMaxSampleGapMs, no axis moved more than the allowed spread, and no axis'
  // mean shifted more than the allowed drift between the two halves. Zero-mean
  // shake (hand tremor) passes; a bar being moved or still settling does not.
  bool still() const;
  // Mean gyro reading over the window: the bias, valid when still().
  Vec3 mean() const;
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
  int head_ = 0;   // oldest entry
  int count_ = 0;
  uint32_t windowMs_ = kBiasWindowMs;
  float maxSpreadDps_ = kBiasMaxSpreadDps;
  float maxDriftDps_ = kBiasMaxDriftDps;
};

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
  float sweepDeg = kSweepDegDefault;  // S; clamped to kSweepDegMin..kSweepDegMax
  bool mirror = false;                // paint the last column first
  // +1 or -1: only a sweep that turns this way starts a pass (repeat takes,
  // so the return swing cannot start one). 0: either way.
  int requiredDirection = 0;
};

// What the slit should show right now.
struct SlitCommand {
  bool lit = false;
  int column = 0;  // strip column, mirror already applied; 0 when dark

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
  // Timed pace: starts painting at once, column = floor(elapsed / duration * N).
  void beginTimed(const SweepParams &params, uint32_t durationMs, uint32_t nowUs);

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

  float yawRateDps() const { return yawRate_; }
  float yawDeg() const { return yaw_; }             // signed, since painting started
  float usedAngleDeg() const { return used_; }      // swept + lead, what the column comes from
  bool behind() const { return behind_; }           // back over ground already painted
  int direction() const { return direction_; }      // 0 until latched
  int column() const { return column_; }            // before mirroring
  float progress() const;                           // 0..1 of the columns shown so far
  SweepStats stats() const;

 private:
  void resetPass(const SweepParams &params, uint32_t nowUs);
  void startPainting(uint32_t tUs, float rate);
  void finish(SweepState state, uint32_t tUs);
  int mapColumn(int column) const { return params_.mirror ? params_.columns - 1 - column : column; }

  SweepParams params_;
  SweepState state_ = SweepState::Idle;
  bool timed_ = false;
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
