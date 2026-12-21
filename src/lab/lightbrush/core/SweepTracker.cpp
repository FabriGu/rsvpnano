#include "lab/lightbrush/core/SweepTracker.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "lab/lightbrush/core/ArcMap.h"

namespace lab::lightbrush {

namespace {

constexpr uint32_t kUsPerMs = 1000;

}  // namespace

// ---------------------------------------------------------------------------
// SweepTracker
// ---------------------------------------------------------------------------

void SweepTracker::resetPass(const SweepParams &params, uint32_t nowUs) {
  params_ = params;
  params_.columns = std::clamp(params.columns, 1, kMaxStripColumns);
  params_.sweepDeg = clampSweepDeg(params.sweepDeg);
  params_.requiredDirection = std::clamp(params.requiredDirection, -1, 1);
  beginUs_ = startUs_ = endUs_ = lastAdvanceUs_ = nowUs;
  lastSampleUs_ = 0;
  hasSample_ = false;
  candidateActive_ = false;
  candidateSign_ = 1;
  yawRate_ = forwardRate_ = yaw_ = leadAtStart_ = used_ = maxUsed_ = 0.0f;
  direction_ = 0;
  column_ = 0;
  behind_ = false;
  stallMarkYaw_ = 0.0f;
  stallMarkUs_ = nowUs;
  shownMax_ = -1;
  shownCount_ = 0;
  std::memset(shownBits_, 0, sizeof(shownBits_));
}

void SweepTracker::beginGyro(const SweepParams &params, const Vec3 &biasDps, const Vec3 &gravityUnit,
                             uint32_t readyUs) {
  resetPass(params, readyUs);
  timed_ = false;
  leadIn_ = false;
  durationUs_ = 0;
  bias_ = biasDps;
  gravity_ = core::normalized(gravityUnit);
  state_ = SweepState::Waiting;
}

void SweepTracker::beginTimed(const SweepParams &params, uint32_t durationMs, uint32_t nowUs) {
  resetPass(params, nowUs);
  timed_ = true;
  leadIn_ = true;
  durationUs_ = std::max<uint32_t>(durationMs, 1) * kUsPerMs;
  // The clock starts when the lead-in ends.
  startUs_ = lastAdvanceUs_ = nowUs + kTimedLeadInMs * kUsPerMs;
  state_ = SweepState::Painting;
}

void SweepTracker::startPainting(uint32_t tUs, float rate) {
  state_ = SweepState::Painting;
  startUs_ = lastAdvanceUs_ = tUs;
  yaw_ = 0.0f;  // this instant is angle zero
  // The lead puts the column where the bar will be when the light reaches the
  // lens. Taking the same lead off as the origin keeps column 0 from being
  // skipped when the sweep starts fast: the whole picture just sits
  // rate * latency further along, which nobody can see.
  leadAtStart_ = std::fabs(rate) * leadSeconds();
  // The start hold already showed which way the bar is going.
  direction_ = params_.requiredDirection != 0 ? params_.requiredDirection : candidateSign_;
  forwardRate_ = std::fabs(rate);
  used_ = maxUsed_ = 0.0f;
  column_ = 0;
  behind_ = false;
  stallMarkYaw_ = 0.0f;
  stallMarkUs_ = tUs;
}

void SweepTracker::finish(SweepState state, uint32_t tUs) {
  state_ = state;
  endUs_ = tUs;
}

void SweepTracker::feedGyro(float gx, float gy, float gz, uint32_t tUs) {
  if (timed_ || (state_ != SweepState::Waiting && state_ != SweepState::Painting)) {
    return;
  }
  const float rate = core::dot(Vec3{gx - bias_.x, gy - bias_.y, gz - bias_.z}, gravity_);
  const uint32_t dtUs = tUs - lastSampleUs_;
  // A step is only trusted when it follows the previous sample closely.
  const bool dtOk = hasSample_ && dtUs > 0 && dtUs <= kMaxSampleGapMs * kUsPerMs;
  const float previousRate = yawRate_;
  yawRate_ = rate;
  lastSampleUs_ = tUs;
  hasSample_ = true;

  if (state_ == SweepState::Waiting) {
    const int sign = rate >= 0.0f ? 1 : -1;
    const bool fast = std::fabs(rate) > kStartRateDps &&
                      (params_.requiredDirection == 0 || sign == params_.requiredDirection);
    if (!fast) {
      candidateActive_ = false;
    } else if (!candidateActive_ || sign != candidateSign_ || !dtOk) {
      candidateActive_ = true;
      candidateSign_ = sign;
      candidateSinceUs_ = tUs;
    } else if (tUs - candidateSinceUs_ >= kStartHoldMs * kUsPerMs) {
      startPainting(tUs, rate);
    }
    return;
  }

  // Painting. A gap longer than kMaxSampleGapMs is skipped, never filled in
  // with a guessed angle.
  if (dtOk) {
    yaw_ += 0.5f * (previousRate + rate) * (static_cast<float>(dtUs) * 1e-6f);
  }
  const float forward = static_cast<float>(direction_);
  const float swept = forward * yaw_;
  forwardRate_ = forward * rate;
  const float lead = forwardRate_ > 0.0f ? forwardRate_ * leadSeconds() : 0.0f;
  used_ = std::max(0.0f, swept + lead - leadAtStart_);
  if (used_ > maxUsed_) {
    maxUsed_ = used_;
    lastAdvanceUs_ = tUs;
  }
  // The picture only ever moves forward. A small dip is wobble in the lead and
  // holds the furthest column; a real step back goes dark until the bar is
  // where it left off, so nothing is painted twice.
  behind_ = maxUsed_ - used_ > kBacktrackToleranceDeg;
  if (!behind_) {
    column_ = arcColumn(maxUsed_, params_.sweepDeg, params_.columns);
  }

  if (used_ >= params_.sweepDeg) {
    finish(SweepState::Completed, tUs);
    return;
  }
  if (std::fabs(yaw_ - stallMarkYaw_) >= kStallMoveDeg) {
    stallMarkYaw_ = yaw_;
    stallMarkUs_ = tUs;
  } else if (tUs - stallMarkUs_ >= kStallMs * kUsPerMs) {
    // The sweep ended when the bar last moved forward, not now.
    finish(progress() >= kStallMinProgress ? SweepState::Stalled : SweepState::FalseStart, lastAdvanceUs_);
  }
}

void SweepTracker::tick(uint32_t nowUs) {
  if (state_ == SweepState::Waiting) {
    if (nowUs - beginUs_ >= kArmTimeoutMs * kUsPerMs) {
      finish(SweepState::TimedOut, nowUs);
    }
    return;
  }
  if (state_ != SweepState::Painting) {
    return;
  }
  if (timed_) {
    // Signed: before the lead-in ends, nowUs is behind startUs_.
    const int32_t sinceStartUs = static_cast<int32_t>(nowUs - startUs_);
    leadIn_ = sinceStartUs < 0;
    if (leadIn_) {
      return;
    }
    const uint32_t elapsedUs = static_cast<uint32_t>(sinceStartUs);
    if (elapsedUs >= durationUs_) {
      finish(SweepState::Completed, nowUs);
      return;
    }
    column_ = static_cast<int>(static_cast<uint64_t>(elapsedUs) * static_cast<uint64_t>(params_.columns) /
                               durationUs_);
    return;
  }
  if (nowUs - startUs_ >= kMaxPaintMs * kUsPerMs) {
    finish(progress() >= kStallMinProgress ? SweepState::Stalled : SweepState::FalseStart, lastAdvanceUs_);
  }
}

SlitCommand SweepTracker::command() const {
  SlitCommand command;
  if (state_ != SweepState::Painting) {
    return command;
  }
  // Timed: the lead-in. Gyro: the rate gate (too slow, stopped, or the return
  // swing), and ground that is already in the photo.
  if (timed_ ? leadIn_ : (forwardRate_ < kMinPaintRateDps || behind_)) {
    return command;
  }
  command.lit = true;
  command.column = column_;
  return command;
}

void SweepTracker::noteShown(const SlitCommand &shown) {
  if (!shown.lit || shown.column < 0 || shown.column >= params_.columns) {
    return;
  }
  const int column = shown.column;
  const uint32_t bit = 1u << (column % 32);
  if ((shownBits_[column / 32] & bit) == 0) {
    shownBits_[column / 32] |= bit;
    ++shownCount_;
  }
  if (column > shownMax_) {
    shownMax_ = column;
  }
}

float SweepTracker::progress() const {
  return static_cast<float>(shownMax_ + 1) / static_cast<float>(std::max(params_.columns, 1));
}

SweepStats SweepTracker::stats() const {
  SweepStats stats;
  stats.durationMs = (endUs_ - startUs_) / kUsPerMs;
  stats.sweptDeg = timed_ ? 0.0f : std::min(maxUsed_, params_.sweepDeg);
  stats.columnsShown = shownCount_;
  const bool everPainted = state_ == SweepState::Painting || painted() || state_ == SweepState::FalseStart;
  stats.columnsPassed = !everPainted ? 0 : (state_ == SweepState::Completed ? params_.columns : column_ + 1);
  stats.columns = params_.columns;
  stats.direction = direction_;
  stats.timed = timed_;
  return stats;
}

}  // namespace lab::lightbrush
