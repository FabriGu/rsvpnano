#include "lab/rainstick/core/SandTimer.h"

#include <cmath>

namespace lab::rainstick {

void SandTimer::configure(uint32_t durationMs) {
  durationMs_ = durationMs;
  intervalMs_ = durationMs / static_cast<uint32_t>(kGrainCount);
  state_ = intervalMs_ == 0 ? TimerState::Off : TimerState::Idle;
  lastMeterMs_ = 0;
  runDir_ = 0;
  lastLeft_ = 0;
  tippedEmpty_ = false;
}

SandTimer::Step SandTimer::update(float g, int grainsLeftOfNeck, uint32_t nowMs) {
  Step step;
  if (state_ == TimerState::Off) {
    return step;
  }
  lastLeft_ = grainsLeftOfNeck;
  const bool tipped = std::fabs(g) >= kTimerTipG;
  const int dir = g >= 0.0f ? 1 : -1;
  const int uphill = dir > 0 ? grainsLeftOfNeck : kGrainCount - grainsLeftOfNeck;
  tippedEmpty_ = tipped && uphill <= 0;

  if (state_ != TimerState::Running) {
    // Idle, Paused or Done: tipped with sand on top (for Done: turned over).
    if (tipped && uphill > 0) {
      state_ = TimerState::Running;
      runDir_ = dir;
      lastMeterMs_ = nowMs;  // no catch-up for the time spent paused
    }
    return step;
  }
  if (tipped) {
    runDir_ = dir;  // the side on top is the one being run
  }
  // Empty before flat: a bar laid down right after the last grain went
  // through still finishes.
  if ((runDir_ > 0 ? grainsLeftOfNeck : kGrainCount - grainsLeftOfNeck) <= 0) {
    state_ = TimerState::Done;
    step.done = true;
    return step;
  }
  if (!tipped) {
    state_ = TimerState::Paused;
    return step;
  }
  const uint32_t due = (nowMs - lastMeterMs_) / intervalMs_;
  if (due > static_cast<uint32_t>(kTimerMaxMeters)) {
    step.meters = kTimerMaxMeters;
    lastMeterMs_ = nowMs;  // a stall is dropped, not owed
  } else {
    step.meters = static_cast<int>(due);
    lastMeterMs_ += due * intervalMs_;
  }
  step.meterDir = step.meters > 0 ? dir : 0;
  return step;
}

uint32_t SandTimer::remainingMs() const {
  const int right = kGrainCount - lastLeft_;
  int uphill;
  if (runDir_ > 0) {
    uphill = lastLeft_;
  } else if (runDir_ < 0) {
    uphill = right;
  } else {
    uphill = lastLeft_ > right ? lastLeft_ : right;
  }
  return static_cast<uint32_t>(uphill) * intervalMs_;
}

}  // namespace lab::rainstick
