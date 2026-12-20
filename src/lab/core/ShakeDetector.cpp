#include "lab/core/ShakeDetector.h"

namespace lab::core {

void ShakeDetector::configure(const ShakeConfig &config) {
  config_ = config;
  reset();
}

void ShakeDetector::reset() {
  gravity_.reset();
  axis_ = Vec3{};
  previousHp_ = Vec3{};
  hasSample_ = false;
  sequenceOpen_ = false;
  zone_ = 0;
  lastSign_ = 0;
  count_ = 0;
  inRefractory_ = false;
  suspectSeen_ = false;
  lastHighPassG_ = 0.0f;
}

void ShakeDetector::restartSequence(int sign, uint32_t tMs) {
  sequenceOpen_ = true;
  count_ = 1;
  lastSign_ = sign;
  firstCrossMs_ = tMs;
  lastCrossMs_ = tMs;
}

// Where between two samples the signal reached the threshold, by straight line.
uint32_t ShakeDetector::crossingTimeMs(float previous, float current, float threshold,
                                       uint32_t previousMs, uint32_t currentMs) const {
  const float span = current - previous;
  if (span <= 1e-6f || previous >= threshold) {
    return currentMs;
  }
  const float fraction = clampf((threshold - previous) / span, 0.0f, 1.0f);
  return previousMs + static_cast<uint32_t>(fraction * static_cast<float>(currentMs - previousMs));
}

bool ShakeDetector::feed(float ax, float ay, float az, uint32_t tMs) {
  if (!hasSample_) {
    hasSample_ = true;
    lastSampleMs_ = tMs;
    gravity_.update(ax, ay, az, 0.0f, config_.gravityTauMs);
    return false;
  }

  const uint32_t dtMs = tMs - lastSampleMs_;
  if (dtMs == 0) {
    return false;  // duplicate timestamp: nothing new to learn
  }
  const uint32_t previousMs = lastSampleMs_;
  lastSampleMs_ = tMs;

  if (dtMs > kShakeStaleGapMs) {
    // The sensor went away for a while. Old crossings and the old gravity
    // estimate say nothing about now.
    gravity_.reset();
    gravity_.update(ax, ay, az, 0.0f, config_.gravityTauMs);
    sequenceOpen_ = false;
    zone_ = 0;
    count_ = 0;
    lastHighPassG_ = 0.0f;
    previousHp_ = Vec3{};
    return false;
  }

  // High-pass = sample minus gravity, taken before gravity absorbs the sample.
  const Vec3 g = gravity_.value();
  const Vec3 hp{ax - g.x, ay - g.y, az - g.z};
  const float hpLen = length(hp);
  lastHighPassG_ = hpLen;
  const Vec3 previousHp = previousHp_;
  previousHp_ = hp;

  // Gravity follows slowly, with each sample's pull clamped.
  const float clamp = kShakeGravityInnovationClampG;
  gravity_.update(g.x + clampf(hp.x, -clamp, clamp), g.y + clampf(hp.y, -clamp, clamp),
                  g.z + clampf(hp.z, -clamp, clamp), static_cast<float>(dtMs),
                  config_.gravityTauMs);

  if (config_.suspectG > 0.0f && hpLen >= config_.suspectG) {
    suspectSeen_ = true;
    lastSuspectMs_ = tMs;
  }

  if (inRefractory_) {
    if (static_cast<int32_t>(tMs - refractoryUntilMs_) < 0) {
      return false;
    }
    inRefractory_ = false;
    zone_ = 0;
  }

  if (sequenceOpen_) {
    const float projection = dot(hp, axis_);
    int zone = 0;
    if (projection >= config_.peakG) {
      zone = 1;
    } else if (projection <= -config_.peakG) {
      zone = -1;
    }
    const int previousZone = zone_;
    zone_ = zone;

    // A new crossing is an entry into the peak zone opposite the last one.
    // Dipping out and back on the same side is still the same swing.
    const bool newCrossing = zone != 0 && zone != previousZone && zone != lastSign_;
    if (newCrossing) {
      // Entering the - zone is the mirrored signal reaching +peak.
      const float sign = static_cast<float>(zone);
      uint32_t crossMs = crossingTimeMs(dot(previousHp, axis_) * sign, projection * sign,
                                        config_.peakG, previousMs, tMs);
      if (static_cast<int32_t>(crossMs - lastCrossMs_) < 0) {
        crossMs = lastCrossMs_;
      }

      const uint32_t gapMs = crossMs - lastCrossMs_;
      if (gapMs < config_.minGapMs || gapMs > config_.maxGapMs ||
          crossMs - firstCrossMs_ > config_.windowMs) {
        // Too fast to be a hand (ringing after a knock), too slow (walking), or
        // too spread out: this crossing starts a fresh sequence on the same axis.
        restartSequence(zone, crossMs);
        return false;
      }

      ++count_;
      lastSign_ = zone;
      lastCrossMs_ = crossMs;
      if (count_ < config_.crossings) {
        return false;
      }

      onsetMs_ = firstCrossMs_;
      sequenceOpen_ = false;
      count_ = 0;
      zone_ = 0;
      inRefractory_ = true;
      refractoryUntilMs_ = tMs + config_.refractoryMs;
      return true;
    }

    if (tMs - lastCrossMs_ <= config_.maxGapMs) {
      return false;
    }
    // Nobody continued the sequence within maxGap: it is over. Forget its axis
    // and let this sample start a new one if it is strong enough.
    sequenceOpen_ = false;
    count_ = 0;
    zone_ = 0;
  }

  if (hpLen < config_.peakG) {
    return false;
  }
  axis_ = normalized(hp);  // this direction is "+" for the whole sequence
  zone_ = 1;
  restartSequence(1, crossingTimeMs(dot(previousHp, axis_), hpLen, config_.peakG, previousMs, tMs));
  return false;
}

bool ShakeDetector::suspect(uint32_t nowMs) const {
  if (inRefractory_) {
    return false;
  }
  if (sequenceOpen_ && nowMs - lastCrossMs_ <= config_.maxGapMs) {
    return true;
  }
  return suspectSeen_ && nowMs - lastSuspectMs_ <= kShakeSuspectHoldMs;
}

}  // namespace lab::core
