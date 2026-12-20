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
// After a keep the bar has to come to rest (RestGate) before another gesture
// counts. The moment it does, both detectors are re-armed. Without that, their
// own dead times (1.5 s each) would swallow the second shake, the one that
// says "not that sentence, the one before", whenever the reader reacts to the
// replay within a second or so. The rest rule already guarantees that the
// first shake is over, so the dead time has nothing left to protect.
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

  // A keep (or swap) was just confirmed; nowMs is after its beep and redraws.
  void onKeep(uint32_t nowMs) { rest_.onKeep(nowMs); }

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

// The pending keep is written when the swap window closes. The window is
// timed from the end of the confirmation (beep and replay), and stays open
// while a gesture is still forming, for at most kSwapGraceMs more: a second
// shake begun just inside the window still swaps instead of counting as new.
inline bool swapWindowClosed(uint32_t nowMs, uint32_t openedMs, bool gestureInProgress) {
  if (!elapsed(nowMs, openedMs, kSwapWindowMs)) {
    return false;
  }
  return !gestureInProgress || elapsed(nowMs, openedMs, kSwapWindowMs + kSwapGraceMs);
}

}  // namespace lab::keepsake
