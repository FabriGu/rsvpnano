#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// A stable number for a book path, so the guard does not hold strings.
uint32_t bookIdFor(const char *path);

enum class KeepVerdict : uint8_t {
  Accept,
  Duplicate,  // same book and sentence start as a recent keep: "ALREADY KEPT"
  Burst,      // too many keeps in a minute: something is shaking the device
};

// The rules that stand between a detected gesture and a line on the card:
// whether capture is armed at all, a burst limit, and a duplicate check.
class KeepGuard {
 public:
  // Capture listens only when it is switched on and someone is plausibly
  // reading: the reader is playing, or it is paused and a button or the screen
  // was touched within kPausedArmMs. A keep is not an input.
  static bool armed(bool enabled, bool playing, uint32_t msSinceLastInput);

  void reset();

  // Judges a keep without recording it. More than kBurstMaxKeeps keeps inside
  // kBurstWindowMs starts a lockout of kBurstLockoutMs.
  KeepVerdict check(uint32_t bookId, uint32_t sentenceStart, uint32_t nowMs);

  // An accepted keep.
  void record(uint32_t bookId, uint32_t sentenceStart, uint32_t nowMs);

  // The newest keep was swapped for another sentence. Not a new keep for the
  // burst rule.
  void replaceLast(uint32_t bookId, uint32_t sentenceStart);

  // The newest keep did not happen after all (swap landed on a duplicate, or
  // the card refused the write): it may be kept again and does not count
  // toward a burst.
  void forgetLast();

  // True when a keep OTHER than the newest one matches.
  bool matchesEarlier(uint32_t bookId, uint32_t sentenceStart) const;

  bool lockedOut(uint32_t nowMs) const;

 private:
  struct Kept {
    uint32_t bookId = 0;
    uint32_t sentenceStart = 0;
  };
  const Kept &recent(size_t age) const;  // 0 = newest

  Kept recent_[kDuplicateMemory];
  size_t recentHead_ = 0;   // next slot to write
  size_t recentCount_ = 0;
  uint32_t times_[kBurstMaxKeeps] = {};
  size_t timeHead_ = 0;
  size_t timeCount_ = 0;
  bool lockout_ = false;
  uint32_t lockoutStartMs_ = 0;
};

// One long shake must be one keep. The shake detector re-arms after its
// refractory time while the hand may still be going, and a second detection
// would be read as "swap to the previous sentence". After a keep, further
// gestures are ignored until the bar has been at rest (under kRestLevelG) for
// kRestMs.
class RestGate {
 public:
  void reset() { rested_ = true; }
  // A keep (or swap) was just confirmed.
  void onKeep(uint32_t nowMs) {
    rested_ = false;
    lastStrongMs_ = nowMs;
  }
  // Every new accelerometer sample: its high-passed level and time.
  void onSample(float highPassG, uint32_t tMs) {
    if (highPassG >= kRestLevelG) {
      lastStrongMs_ = tMs;
    } else if (!rested_ && tMs - lastStrongMs_ >= kRestMs) {
      rested_ = true;
    }
  }
  bool rested() const { return rested_; }

 private:
  bool rested_ = true;
  uint32_t lastStrongMs_ = 0;
};

}  // namespace lab::keepsake
