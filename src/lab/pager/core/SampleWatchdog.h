#pragma once

#include <cstdint>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

// Notices a motion sensor that stops answering in the middle of a session (and
// one that comes back). A bar lying still on the desk still delivers a sample
// about ten times a second, so kImuLostMs of silence means the reads fail.
class SampleWatchdog {
 public:
  enum class Event : uint8_t { None, Lost, Back };

  // alive: whether the sensor answered when the session started.
  void reset(bool alive, uint32_t nowMs) {
    alive_ = alive;
    lastSampleMs_ = nowMs;
  }

  // Call every loop with whether a new sample arrived on this pass.
  Event step(bool gotSample, uint32_t nowMs) {
    if (gotSample) {
      lastSampleMs_ = nowMs;
      if (alive_) {
        return Event::None;
      }
      alive_ = true;
      return Event::Back;
    }
    if (alive_ && elapsedMs(nowMs, lastSampleMs_) >= kImuLostMs) {
      alive_ = false;
      return Event::Lost;
    }
    return Event::None;
  }

  bool alive() const { return alive_; }

 private:
  bool alive_ = false;
  uint32_t lastSampleMs_ = 0;
};

}  // namespace lab::pager
