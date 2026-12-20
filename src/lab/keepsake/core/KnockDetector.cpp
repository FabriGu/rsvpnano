#include "lab/keepsake/core/KnockDetector.h"

namespace lab::keepsake {

using core::Vec3;

void KnockDetector::configure(const KnockConfig &config) {
  config_ = config;
  reset();
}

void KnockDetector::reset() {
  gravity_.reset();
  stillReference_ = Vec3{};
  state_ = State::Idle;
  hasSample_ = false;
  still_ = false;
  quietRun_ = false;
  inRefractory_ = false;
  lastHighPassG_ = 0.0f;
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

// Not a double knock. A fresh stretch of quiet is needed before the next try.
void KnockDetector::abandon() {
  state_ = State::Idle;
  quietRun_ = false;
}

void KnockDetector::clearRefractory() {
  if (inRefractory_) {
    inRefractory_ = false;
    abandon();
  }
}

// The first sample of a burst. It need not be the loudest one.
void KnockDetector::beginKnock(State state, uint32_t tMs, bool peak) {
  state_ = state;
  knockStartMs_ = tMs;
  lastActiveMs_ = tMs;
  knockPeaked_ = peak;
}

bool KnockDetector::feed(float ax, float ay, float az, uint32_t tMs) {
  if (!hasSample_) {
    hasSample_ = true;
    gravity_.reset();
    stillReference_ = gravity_.update(ax, ay, az, 0.0f, static_cast<float>(config_.gravityTauMs));
    restart(tMs);
    return false;
  }

  const uint32_t dtMs = tMs - lastSampleMs_;
  if (dtMs == 0) {
    return false;  // duplicate timestamp
  }
  if (dtMs > config_.staleGapMs) {
    // The stream stopped for a while: stillness and quiet cannot be vouched for.
    gravity_.reset();
    stillReference_ = gravity_.update(ax, ay, az, 0.0f, static_cast<float>(config_.gravityTauMs));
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
  const float clamp = config_.gravityClampG;
  const Vec3 &gravity =
      gravity_.update(g.x + core::clampf(hp.x, -clamp, clamp), g.y + core::clampf(hp.y, -clamp, clamp),
                      g.z + core::clampf(hp.z, -clamp, clamp), static_cast<float>(dtMs),
                      static_cast<float>(config_.gravityTauMs));
  const Vec3 drift{gravity.x - stillReference_.x, gravity.y - stillReference_.y,
                   gravity.z - stillReference_.z};
  if (core::length(drift) > config_.standStillToleranceG) {
    stillReference_ = gravity;
    stillSinceMs_ = tMs;
  }
  still_ = tMs - stillSinceMs_ >= config_.standStillMs;

  if (inRefractory_) {
    if (static_cast<int32_t>(tMs - refractoryUntilMs_) < 0) {
      return false;
    }
    inRefractory_ = false;
    abandon();
  }

  const bool quiet = level < config_.quietG;
  const bool peak = level >= config_.peakG;

  switch (state_) {
    case State::Idle:
      if (quiet) {
        if (!quietRun_) {
          quietRun_ = true;
          quietSinceMs_ = tMs;
        }
        return false;
      }
      if (quietRun_ && wasStill && tMs - quietSinceMs_ >= config_.quietMs) {
        // Something broke a long enough quiet on a still bar. Whether it is a
        // knock is decided when the burst is over.
        firstStartMs_ = tMs;
        beginKnock(State::FirstKnock, tMs, peak);
        return false;
      }
      quietRun_ = false;  // movement with no clean quiet before it
      return false;

    case State::FirstKnock:
    case State::SecondKnock:
      if (!quiet) {
        lastActiveMs_ = tMs;
        knockPeaked_ = knockPeaked_ || peak;
        if (tMs - knockStartMs_ > config_.maxWidthMs) {
          abandon();  // too long to be a knock: a shake, a shove, being picked up
        }
        return false;
      }
      if (tMs - lastActiveMs_ < config_.settleMs) {
        return false;  // the ring-down may be passing through zero
      }
      if (!knockPeaked_) {
        // Too soft to be a knock (a cup put down, a cable brushed). It has
        // been quiet since it ended.
        state_ = State::Idle;
        quietRun_ = true;
        quietSinceMs_ = lastActiveMs_;
        return false;
      }
      state_ = state_ == State::FirstKnock ? State::Between : State::After;
      return false;

    case State::Between:
      if (!quiet) {
        const uint32_t gapMs = tMs - firstStartMs_;
        if (gapMs < config_.gapMinMs || gapMs > config_.gapMaxMs) {
          abandon();
          return false;
        }
        beginKnock(State::SecondKnock, tMs, peak);
        return false;
      }
      if (tMs - firstStartMs_ > config_.gapMaxMs) {
        // A single knock. It has been quiet since it ended, so a new pair may
        // start once quietMs has passed.
        state_ = State::Idle;
        quietRun_ = true;
        quietSinceMs_ = lastActiveMs_;
      }
      return false;

    case State::After:
      if (!quiet) {
        abandon();  // a third knock, or the bar is being handled
        return false;
      }
      if (tMs - lastActiveMs_ < config_.quietMs) {
        return false;
      }
      onsetMs_ = firstStartMs_;
      inRefractory_ = true;
      refractoryUntilMs_ = tMs + config_.refractoryMs;
      state_ = State::Idle;
      quietRun_ = false;
      return true;
  }
  return false;
}

}  // namespace lab::keepsake
