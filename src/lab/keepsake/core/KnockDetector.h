#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// Why the last knock candidate was dropped, for the tuning pass. Capture logs
// it as "[keepsake] knock rejected: <REASON>"; docs/lab/keepsake.md maps each
// one to the constant to change.
enum class KnockReject : uint8_t {
  None,
  TooWide,        // a burst outlasted kKnockMaxWidthMs: a shake, a shove, a ringing stand
  TooSoft,        // a burst never reached kKnockPeakG
  GapShort,       // the second knock came sooner than kKnockGapMinMs
  GapLong,        // no second knock within kKnockGapMaxMs
  ThirdKnock,     // another knock inside kKnockQuietMs after the second
  NotStill,       // a knock on a bar not still for kStandStillMs
  NoQuietBefore,  // a knock with less than kKnockQuietMs of quiet before it
  NoQuietAfter,   // weaker activity inside kKnockQuietMs after the second knock
};

const char *knockRejectName(KnockReject reason);

// Detects a deliberate double knock on a bar that is standing still (on a
// stand or a desk), where a shake is not possible. Every threshold is a k*
// constant from KeepsakeTuning.h.
//
// The signal is the size of the accelerometer reading minus a slow gravity
// estimate. A knock is a short burst: it starts at the first sample that is
// not quiet (kKnockQuietG), reaches kKnockPeakG somewhere in the burst, and its
// last non-quiet sample comes no more than kKnockMaxWidthMs after its first.
// The accelerometer's low-pass spreads a knock over several samples, so the
// rise may take a few of them, and the ring-down may dip under the quiet level
// and come back: the burst is over only once it has stayed quiet for
// kKnockSettleMs.
//
// A double knock is two bursts kKnockGapMinMs to kKnockGapMaxMs apart (start
// to start), with nothing else going on: quiet for kKnockQuietMs before the
// first, quiet between them, quiet for kKnockQuietMs after the second. One
// knock, three knocks, a burst that never reaches the peak, a shake, a set-down
// bump and anything while the bar is being moved (gravity not steady for
// kStandStillMs) are not a double knock.
class KnockDetector {
 public:
  void reset();

  // Feed one NEW sample (g units, sample time in ms). Returns true on the
  // sample that completes a double knock, kKnockQuietMs after the second knock.
  bool feed(float ax, float ay, float az, uint32_t tMs);

  // Start of the first knock of the pair that last fired.
  uint32_t onsetMs() const { return onsetMs_; }
  // The bar has been still for kStandStillMs (as of the last sample).
  bool still() const { return still_; }
  float lastHighPassG() const { return lastHighPassG_; }

  // A knock has been seen and the pair is not yet decided.
  bool inProgress() const { return state_ != State::Idle; }

  // The last dropped candidate, and how many have been dropped so far (a new
  // count means a new candidate: log it once).
  KnockReject lastReject() const { return lastReject_; }
  uint32_t rejectCount() const { return rejectCount_; }

 private:
  enum class State : uint8_t { Idle, FirstKnock, Between, SecondKnock, After };

  void restart(uint32_t tMs);
  void abandon(KnockReject reason);
  void reject(KnockReject reason);
  void quietSince(uint32_t tMs);
  void beginKnock(State state, uint32_t tMs, bool peak);

  core::GravityFilter gravity_;
  core::Vec3 stillReference_;
  State state_ = State::Idle;
  bool hasSample_ = false;
  bool still_ = false;
  bool quietRun_ = false;       // Idle: the signal has been quiet since quietSinceMs_
  uint32_t lastSampleMs_ = 0;
  uint32_t stillSinceMs_ = 0;
  uint32_t quietSinceMs_ = 0;
  uint32_t firstStartMs_ = 0;
  uint32_t knockStartMs_ = 0;   // start of the knock in progress
  uint32_t lastActiveMs_ = 0;   // last sample that was not quiet
  bool knockPeaked_ = false;    // the knock in progress has reached kKnockPeakG
  uint32_t onsetMs_ = 0;
  float lastHighPassG_ = 0.0f;
  KnockReject lastReject_ = KnockReject::None;
  uint32_t rejectCount_ = 0;
};

}  // namespace lab::keepsake
