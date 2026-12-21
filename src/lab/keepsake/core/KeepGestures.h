#pragma once

#include <cstdint>

#include "lab/core/ShakeDetector.h"
#include "lab/keepsake/core/Elapsed.h"
#include "lab/keepsake/core/KeepGuard.h"
#include "lab/keepsake/core/KeepsakeTuning.h"
#include "lab/keepsake/core/KnockDetector.h"

namespace lab::keepsake {

enum class KeepGesture : uint8_t { None, Shake, Knock };

// Everything between an accelerometer sample and "the reader asked for a
// keep": the shake detector, the knock detector and the rule that one long
// shake is one keep.
//
// Every gesture feed() reports starts RestGate: the bar has to come to rest
// before the next one counts. That is the only dead time. The detectors have
// none of their own, so the correction ("not that sentence, the one before")
// is heard as soon as the hand has stopped, however quickly it follows.
class KeepGestures {
 public:
  void reset();

  // Feed one NEW sample (g units, sample time in ms). Returns the gesture this
  // sample completed, or None. A gesture made before the bar came to rest
  // after the last keep is not reported; suppressed() then says so.
  KeepGesture feed(float ax, float ay, float az, uint32_t tMs, bool knockEnabled);

  // When the gesture last reported began (first shake crossing, first knock).
  uint32_t onsetMs() const { return onsetMs_; }
  bool suppressed() const { return suppressed_; }

  // A gesture was just answered; nowMs is after its cue and redraws, which
  // sample nothing, so rest is timed from then.
  void onKeep(uint32_t nowMs) { rest_.onKeep(nowMs); }

  // The knock detector's reject reason and count, for the tuning log.
  const KnockDetector &knock() const { return knock_; }

  // A shake is under way or a knock is waiting for its partner.
  bool inProgress(uint32_t nowMs) const { return shake_.suspect(nowMs) || knock_.inProgress(); }

  bool rested() const { return rest_.rested(); }

 private:
  core::ShakeDetector shake_{kShake};
  KnockDetector knock_;
  RestGate rest_;
  uint32_t onsetMs_ = 0;
  bool suppressed_ = false;
};

}  // namespace lab::keepsake
