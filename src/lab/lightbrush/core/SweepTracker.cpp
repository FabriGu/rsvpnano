#include "lab/lightbrush/core/SweepTracker.h"

#include <cmath>
#include <cstring>

#include "lab/lightbrush/core/ArcMap.h"

namespace lab::lightbrush {

namespace {

constexpr uint32_t kUsPerMs = 1000;
constexpr float kLeadSeconds = kLatencyMs / 1000.0f;

}  // namespace

// ---------------------------------------------------------------------------
// StillnessWindow
// ---------------------------------------------------------------------------

void StillnessWindow::reset(uint32_t windowMs, float maxSpreadDps, float maxDriftDps) {
  windowMs_ = windowMs;
  maxSpreadDps_ = maxSpreadDps;
  maxDriftDps_ = maxDriftDps;
  head_ = 0;
  count_ = 0;
}

void StillnessWindow::feed(float gx, float gy, float gz, uint32_t tMs) {
  // Nothing is known about the time inside a hole, so stillness starts over.
  if (count_ > 0 && tMs - entry(count_ - 1).tMs > kMaxSampleGapMs) {
    head_ = 0;
    count_ = 0;
  }
  if (count_ == kCapacity) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
  ring_[(head_ + count_) % kCapacity] = Entry{gx, gy, gz, tMs};
  ++count_;
  while (count_ > 1 && tMs - entry(0).tMs > windowMs_) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
}

float StillnessWindow::spreadDps() const {
  if (count_ == 0) {
    return 0.0f;
  }
  const Entry &first = entry(0);
  float lo[3] = {first.gx, first.gy, first.gz};
  float hi[3] = {first.gx, first.gy, first.gz};
  for (int i = 1; i < count_; ++i) {
    const Entry &e = entry(i);
    const float value[3] = {e.gx, e.gy, e.gz};
    for (int axis = 0; axis < 3; ++axis) {
      lo[axis] = value[axis] < lo[axis] ? value[axis] : lo[axis];
      hi[axis] = value[axis] > hi[axis] ? value[axis] : hi[axis];
    }
  }
  float spread = 0.0f;
  for (int axis = 0; axis < 3; ++axis) {
    spread = hi[axis] - lo[axis] > spread ? hi[axis] - lo[axis] : spread;
  }
  return spread;
}

bool StillnessWindow::still() const {
  if (count_ < kMinSamples) {
    return false;
  }
  const uint32_t spanMs = entry(count_ - 1).tMs - entry(0).tMs;
  const uint32_t needMs = windowMs_ > kCoverSlackMs ? windowMs_ - kCoverSlackMs : 0;
  // A full ring is as much history as there is room for.
  if (spanMs < needMs && count_ < kCapacity) {
    return false;
  }
  return spreadDps() <= maxSpreadDps_ && driftDps() <= maxDriftDps_;
}

float StillnessWindow::driftDps() const {
  const int half = count_ / 2;
  if (half == 0) {
    return 0.0f;
  }
  // Samples arrive evenly enough (a hole restarts the window) that halving by
  // count halves the time.
  float older[3] = {0.0f, 0.0f, 0.0f};
  float newer[3] = {0.0f, 0.0f, 0.0f};
  for (int i = 0; i < half; ++i) {
    const Entry &a = entry(i);
    const Entry &b = entry(count_ - half + i);
    older[0] += a.gx;
    older[1] += a.gy;
    older[2] += a.gz;
    newer[0] += b.gx;
    newer[1] += b.gy;
    newer[2] += b.gz;
  }
  float drift = 0.0f;
  for (int axis = 0; axis < 3; ++axis) {
    const float delta = std::fabs(newer[axis] - older[axis]) / static_cast<float>(half);
    drift = delta > drift ? delta : drift;
  }
  return drift;
}

Vec3 StillnessWindow::mean() const {
  Vec3 sum;
  if (count_ == 0) {
    return sum;
  }
  for (int i = 0; i < count_; ++i) {
    const Entry &e = entry(i);
    sum.x += e.gx;
    sum.y += e.gy;
    sum.z += e.gz;
  }
  const float scale = 1.0f / static_cast<float>(count_);
  return Vec3{sum.x * scale, sum.y * scale, sum.z * scale};
}

// ---------------------------------------------------------------------------
// SweepTracker
// ---------------------------------------------------------------------------

void SweepTracker::resetPass(const SweepParams &params, uint32_t nowUs) {
  params_ = params;
  params_.columns = params.columns < 1 ? 1 : (params.columns > kMaxStripColumns ? kMaxStripColumns : params.columns);
  params_.sweepDeg = clampSweepDeg(params.sweepDeg);
  params_.requiredDirection = params.requiredDirection > 0 ? 1 : (params.requiredDirection < 0 ? -1 : 0);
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
  durationUs_ = 0;
  bias_ = biasDps;
  gravity_ = core::normalized(gravityUnit);
  state_ = SweepState::Waiting;
}

void SweepTracker::beginTimed(const SweepParams &params, uint32_t durationMs, uint32_t nowUs) {
  resetPass(params, nowUs);
  timed_ = true;
  durationUs_ = (durationMs < 1 ? 1 : durationMs) * kUsPerMs;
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
  leadAtStart_ = std::fabs(rate) * kLeadSeconds;
  direction_ = params_.requiredDirection;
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
  if (direction_ == 0 && std::fabs(yaw_) >= kDirLatchDeg) {
    direction_ = yaw_ > 0.0f ? 1 : -1;
  }
  // Until the direction is latched, "forward" is away from the start.
  const int forward = direction_ != 0 ? direction_ : (yaw_ > 0.0f ? 1 : (yaw_ < 0.0f ? -1 : candidateSign_));
  const float swept = static_cast<float>(forward) * yaw_;
  forwardRate_ = static_cast<float>(forward) * rate;
  const float lead = forwardRate_ > 0.0f ? forwardRate_ * kLeadSeconds : 0.0f;
  used_ = swept + lead - leadAtStart_;
  if (used_ < 0.0f) {
    used_ = 0.0f;
  }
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
  const uint32_t elapsedUs = nowUs - startUs_;
  if (timed_) {
    if (elapsedUs >= durationUs_) {
      finish(SweepState::Completed, nowUs);
      return;
    }
    column_ = static_cast<int>(static_cast<uint64_t>(elapsedUs) * static_cast<uint64_t>(params_.columns) /
                               durationUs_);
    return;
  }
  if (elapsedUs >= kMaxPaintMs * kUsPerMs) {
    finish(progress() >= kStallMinProgress ? SweepState::Stalled : SweepState::FalseStart, lastAdvanceUs_);
  }
}

SlitCommand SweepTracker::command() const {
  SlitCommand command;
  if (state_ != SweepState::Painting) {
    return command;
  }
  if (!timed_) {
    // Rate gate (too slow, stopped, or the return swing), and ground that is
    // already in the photo.
    if (forwardRate_ < kMinPaintRateDps || behind_) {
      return command;
    }
  }
  command.lit = true;
  command.column = mapColumn(column_);
  return command;
}

void SweepTracker::noteShown(const SlitCommand &shown) {
  if (!shown.lit || shown.column < 0 || shown.column >= params_.columns) {
    return;
  }
  const int column = mapColumn(shown.column);  // the mapping is its own inverse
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
  return static_cast<float>(shownMax_ + 1) / static_cast<float>(params_.columns < 1 ? 1 : params_.columns);
}

SweepStats SweepTracker::stats() const {
  SweepStats stats;
  stats.durationMs = (endUs_ - startUs_) / kUsPerMs;
  stats.sweptDeg = timed_ ? 0.0f : (maxUsed_ > params_.sweepDeg ? params_.sweepDeg : maxUsed_);
  stats.columnsShown = shownCount_;
  const bool everPainted = state_ == SweepState::Painting || painted() || state_ == SweepState::FalseStart;
  stats.columnsPassed = !everPainted ? 0 : (state_ == SweepState::Completed ? params_.columns : column_ + 1);
  stats.columns = params_.columns;
  stats.direction = direction_;
  stats.timed = timed_;
  return stats;
}

}  // namespace lab::lightbrush
