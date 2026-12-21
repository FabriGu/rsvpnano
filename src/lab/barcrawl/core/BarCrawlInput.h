#pragma once

#include <cmath>
#include <cstdint>

#include "lab/barcrawl/core/BarCrawlGame.h"
#include "lab/barcrawl/core/BarCrawlTuning.h"

// What Bar Crawl makes of raw input, as rules the host can test: when a tilt
// starts a run, and when nobody is playing. Arduino-free.
namespace lab::barcrawl {

// "Tilt the right end down and hold": the start control, so the glass is never
// needed to begin a run. After reset() it is disarmed until the bar has been
// level (|tilt| < kTiltDeadG), so a run that ends tilted toward the exit cannot
// start the next one. Armed, a tilt at or past full speed toward +x held for
// kStartHoldMs fires once and disarms again. NaN (no sample) is neither level
// nor full: it resets the hold.
class StartGate {
 public:
  void reset() {
    armed_ = false;
    holding_ = false;
    progressPermille_ = 0;
  }

  // True once, when the hold completes.
  bool update(float tiltG, Sensitivity sensitivity, uint32_t nowMs) {
    if (!armed_) {
      armed_ = std::fabs(tiltG) < kTiltDeadG;  // false for NaN
      return false;
    }
    if (!(tiltG >= tiltFullG(sensitivity))) {  // also NaN
      holding_ = false;
      progressPermille_ = 0;
      return false;
    }
    if (!holding_) {
      holding_ = true;
      holdStartMs_ = nowMs;
    }
    const uint32_t heldMs = nowMs - holdStartMs_;
    if (heldMs >= kStartHoldMs) {
      reset();
      return true;
    }
    progressPermille_ = static_cast<uint16_t>(heldMs * 1000u / kStartHoldMs);
    return false;
  }

  // 0..999 while holding, 0 otherwise: what the hold meter shows.
  uint16_t progressPermille() const { return progressPermille_; }
  bool armed() const { return armed_; }

 private:
  bool armed_ = false;
  bool holding_ = false;
  uint32_t holdStartMs_ = 0;
  uint16_t progressPermille_ = 0;
};

enum class IdleVerdict : uint8_t {
  Playing,
  Still,       // the tilt has not changed for kIdleStillMs: the bar was put down
  NoProgress,  // no corridor cleared for kIdleNoProgressMs (a pocket moves, but never wins)
};

// Notices a run nobody is playing. A run keeps the device awake, and an
// unattended one never ends by itself (the collapse kills the hero, the
// corridor restarts, for ever), so the mode pauses on any verdict but Playing.
class IdleWatch {
 public:
  void reset(float tiltG, uint32_t nowMs) {
    refTiltG_ = tiltG;
    lastMoveMs_ = nowMs;
    lastProgressMs_ = nowMs;
  }

  // A touch landed or lifted, or a button was pressed.
  void noteInput(uint32_t nowMs) {
    lastMoveMs_ = nowMs;
    lastProgressMs_ = nowMs;
  }

  // A corridor was cleared.
  void noteProgress(uint32_t nowMs) { lastProgressMs_ = nowMs; }

  // Call every frame of a live run with the low-passed long-axis tilt. A hand
  // never holds a tilt to within kIdleTiltDeltaG for long; a table does. A
  // NaN tilt (bad sample) never counts as movement.
  IdleVerdict update(float tiltG, uint32_t nowMs) {
    if (std::fabs(tiltG - refTiltG_) >= kIdleTiltDeltaG) {
      refTiltG_ = tiltG;
      lastMoveMs_ = nowMs;
    }
    if (nowMs - lastMoveMs_ >= kIdleStillMs) {
      return IdleVerdict::Still;
    }
    if (nowMs - lastProgressMs_ >= kIdleNoProgressMs) {
      return IdleVerdict::NoProgress;
    }
    return IdleVerdict::Playing;
  }

 private:
  float refTiltG_ = 0.0f;
  uint32_t lastMoveMs_ = 0;
  uint32_t lastProgressMs_ = 0;
};

}  // namespace lab::barcrawl
