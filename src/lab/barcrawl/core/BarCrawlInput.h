#pragma once

#include <cmath>
#include <cstdint>

#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"

// What Bar Crawl makes of raw input, as rules the host can test: which axes
// the quake detector sees, what counts as a poke, when a finger is resting on
// the glass, and when nobody is playing. Arduino-free.
namespace lab::barcrawl {

// The quake is a flick ACROSS the bar, so the detector never sees the long
// axis (accelerometer X). That axis is the steering axis: a brisk tilt moves
// it by up to 1 g in a fraction of a second, which is far above suspectG and
// used to hold the hero for kSuspectFreezeMs on every dodge. The other two
// axes change by at most 0.13 g when the bar is tipped to full speed.
inline bool feedQuakeDetector(core::ShakeDetector &detector, float ax, float ay, float az,
                              uint32_t tMs) {
  (void)ax;
  return detector.feed(0.0f, ay, az, tMs);
}

// A release pokes when Input called it a tap, or when the finger stayed put
// and lifted within kTouchRestMs: a slow tap under pressure still counts.
// `released` is the tracker's view of the same touch (empty when the touch
// began before the tracker saw it).
inline bool isPokeRelease(bool tapped, const core::TouchGesture &released) {
  return tapped || (released.isTap && released.durationMs <= kTouchRestMs);
}

// True while a contact has been down too long to be a tap. The panel reports
// one contact and a tap is only seen once the glass is empty, so while this
// is true every tap (poke, start, resume) is invisible: the screens say so.
inline bool touchRests(const core::TouchTracker &tracker, uint32_t nowMs) {
  return tracker.active() && tracker.heldMs(nowMs) > kTouchRestMs;
}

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

  // A touch landed or lifted, a button was pressed, a flick was recognised.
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
