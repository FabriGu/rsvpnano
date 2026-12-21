#include "lab/keepsake/core/KnockDetector.h"

namespace lab::keepsake {

using core::Vec3;

const char *knockRejectName(KnockReject reason) {
  switch (reason) {
    case KnockReject::None: return "NONE";
    case KnockReject::TooWide: return "TOO WIDE";
    case KnockReject::TooSoft: return "TOO SOFT";
    case KnockReject::GapShort: return "GAP SHORT";
    case KnockReject::GapLong: return "GAP LONG";
    case KnockReject::ThirdKnock: return "THIRD KNOCK";
    case KnockReject::NotStill: return "NOT STILL";
    case KnockReject::NoQuietBefore: return "NO QUIET BEFORE";
    case KnockReject::NoQuietAfter: return "NO QUIET AFTER";
  }
  return "?";
}

void KnockDetector::reset() {
  gravity_.reset();
  stillReference_ = Vec3{};
  state_ = State::Idle;
  hasSample_ = false;
  still_ = false;
  quietRun_ = false;
  lastHighPassG_ = 0.0f;
  lastReject_ = KnockReject::None;
}

// Starts over from "just saw the first sample": nothing is known about how
// long the bar has been still or quiet.
void KnockDetector::restart(uint32_t tMs) {
  state_ = State::Idle;
  still_ = false;
  quietRun_ = false;
  stillSinceMs_ = tMs;
  lastSampleMs_ = tMs;
  lastHighPassG_ = 0.0f;
}

void KnockDetector::reject(KnockReject reason) {
  lastReject_ = reason;
  ++rejectCount_;
}

// Not a double knock. A fresh stretch of quiet is needed before the next try.
void KnockDetector::abandon(KnockReject reason) {
  reject(reason);
  state_ = State::Idle;
  quietRun_ = false;
}

// Not a double knock, but it has been quiet since the burst ended, so a new
// pair may start once kKnockQuietMs has passed.
void KnockDetector::quietSince(uint32_t tMs) {
  state_ = State::Idle;
  quietRun_ = true;
  quietSinceMs_ = tMs;
}

// The first sample of a burst. It need not be the loudest one.
void KnockDetector::beginKnock(State state, uint32_t tMs, bool peak) {
  state_ = state;
  knockStartMs_ = tMs;
  lastActiveMs_ = tMs;
  knockPeaked_ = peak;
}

bool KnockDetector::feed(float ax, float ay, float az, uint32_t tMs) {
  const float tau = static_cast<float>(kKnockGravityTauMs);
  if (!hasSample_) {
    hasSample_ = true;
    gravity_.reset();
    stillReference_ = gravity_.update(ax, ay, az, 0.0f, tau);
    restart(tMs);
    return false;
  }

  const uint32_t dtMs = tMs - lastSampleMs_;
  if (dtMs == 0) {
    return false;  // duplicate timestamp
  }
  if (dtMs > kKnockStaleGapMs) {
    // The stream stopped for a while: stillness and quiet cannot be vouched for.
    gravity_.reset();
    stillReference_ = gravity_.update(ax, ay, az, 0.0f, tau);
    restart(tMs);
    return false;
  }
  lastSampleMs_ = tMs;

  const Vec3 g = gravity_.value();
  const Vec3 hp{ax - g.x, ay - g.y, az - g.z};
  const float level = core::length(hp);
  lastHighPassG_ = level;

  // Stillness as it was BEFORE this sample, so a knock cannot disqualify itself.
  const bool wasStill = still_;

  // Gravity follows slowly; each sample's pull is clamped so a hard knock
  // does not move "down".
  const float clamp = kKnockGravityClampG;
  const Vec3 &gravity =
      gravity_.update(g.x + core::clampf(hp.x, -clamp, clamp), g.y + core::clampf(hp.y, -clamp, clamp),
                      g.z + core::clampf(hp.z, -clamp, clamp), static_cast<float>(dtMs), tau);
  const Vec3 drift{gravity.x - stillReference_.x, gravity.y - stillReference_.y,
                   gravity.z - stillReference_.z};
  if (core::length(drift) > kStandStillToleranceG) {
    stillReference_ = gravity;
    stillSinceMs_ = tMs;
  }
  still_ = tMs - stillSinceMs_ >= kStandStillMs;

  const bool quiet = level < kKnockQuietG;
  const bool peak = level >= kKnockPeakG;

  switch (state_) {
    case State::Idle:
      if (quiet) {
        if (!quietRun_) {
          quietRun_ = true;
          quietSinceMs_ = tMs;
        }
        return false;
      }
      if (quietRun_ && wasStill && tMs - quietSinceMs_ >= kKnockQuietMs) {
        // Something broke a long enough quiet on a still bar. Whether it is a
        // knock is decided when the burst is over.
        firstStartMs_ = tMs;
        beginKnock(State::FirstKnock, tMs, peak);
        return false;
      }
      if (quietRun_ && peak) {
        // A knock-sized burst straight out of quiet: say why it cannot start a pair.
        reject(wasStill ? KnockReject::NoQuietBefore : KnockReject::NotStill);
      }
      quietRun_ = false;  // movement with no clean quiet before it
      return false;

    case State::FirstKnock:
    case State::SecondKnock:
      if (!quiet) {
        lastActiveMs_ = tMs;
        knockPeaked_ = knockPeaked_ || peak;
        if (tMs - knockStartMs_ > kKnockMaxWidthMs) {
          abandon(KnockReject::TooWide);
        }
        return false;
      }
      if (tMs - lastActiveMs_ < kKnockSettleMs) {
        return false;  // the ring-down may be passing through zero
      }
      if (!knockPeaked_) {
        // A cup put down, a cable brushed. It has been quiet since it ended.
        reject(KnockReject::TooSoft);
        quietSince(lastActiveMs_);
        return false;
      }
      state_ = state_ == State::FirstKnock ? State::Between : State::After;
      return false;

    case State::Between:
      if (!quiet) {
        const uint32_t gapMs = tMs - firstStartMs_;
        if (gapMs < kKnockGapMinMs || gapMs > kKnockGapMaxMs) {
          abandon(gapMs < kKnockGapMinMs ? KnockReject::GapShort : KnockReject::GapLong);
          return false;
        }
        beginKnock(State::SecondKnock, tMs, peak);
        return false;
      }
      if (tMs - firstStartMs_ > kKnockGapMaxMs) {
        reject(KnockReject::GapLong);  // a single knock
        quietSince(lastActiveMs_);
      }
      return false;

    case State::After:
      if (!quiet) {
        abandon(peak ? KnockReject::ThirdKnock : KnockReject::NoQuietAfter);
        return false;
      }
      if (tMs - lastActiveMs_ < kKnockQuietMs) {
        return false;
      }
      // No dead time of its own: after a keep, RestGate (KeepGestures) is the
      // one rule for when the next gesture counts. A new pair needs new quiet.
      onsetMs_ = firstStartMs_;
      state_ = State::Idle;
      quietRun_ = false;
      lastReject_ = KnockReject::None;
      return true;
  }
  return false;
}

}  // namespace lab::keepsake
