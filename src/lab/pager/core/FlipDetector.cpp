#include "lab/pager/core/FlipDetector.h"

#include <cmath>

#include "lab/pager/core/Elapsed.h"

namespace lab::pager {

void FlipDetector::configure(int8_t zSign) {
  zSign_ = zSign > 0 ? 1 : (zSign < 0 ? -1 : 0);
  faceDown_ = false;
  timing_ = false;
}

void FlipDetector::reset() {
  faceDown_ = false;
  timing_ = false;
  learnSign_ = 0;
  tapSign_ = 0;
}

void FlipDetector::noteTap(float az) {
  if (std::isfinite(az) && std::fabs(az) >= kZCalibrateMinG) {
    tapSign_ = az > 0.0f ? 1 : -1;
  }
}

int8_t FlipDetector::learn(float az, float highPassG, uint32_t tMs) {
  const bool flatAndStill = zSign_ == 0 && std::isfinite(az) && std::isfinite(highPassG) &&
                            std::fabs(az) >= kZCalibrateMinG && highPassG < kRaiseG / 2.0f;
  const int8_t sign = !flatAndStill ? 0 : (az > 0.0f ? 1 : -1);
  if (sign == 0 || sign != learnSign_) {
    learnSign_ = sign;  // a new stretch starts (or none)
    learnSinceMs_ = tMs;
    return 0;
  }
  // No tap with this side up yet: keep the stretch and wait for one.
  if (elapsedMs(tMs, learnSinceMs_) < kZLearnMs || tapSign_ != sign) {
    return 0;
  }
  learnSign_ = 0;  // reported once; the caller configures it
  return sign;
}

FlipDetector::Event FlipDetector::feed(float az, uint32_t nowMs) {
  if (zSign_ == 0 || !std::isfinite(az)) {
    timing_ = false;
    return Event::None;
  }
  const float up = az * static_cast<float>(zSign_);  // +1 g when the screen faces up
  const bool wantsChange = faceDown_ ? (up > -kFlipExitG) : (up < -kFlipThresholdG);
  if (!wantsChange) {
    timing_ = false;
    return Event::None;
  }
  if (!timing_) {
    timing_ = true;
    sinceMs_ = nowMs;
    return Event::None;
  }
  if (elapsedMs(nowMs, sinceMs_) < kFlipHoldMs) {
    return Event::None;
  }
  timing_ = false;
  faceDown_ = !faceDown_;
  return faceDown_ ? Event::FaceDown : Event::FaceUp;
}

void RaiseDetector::reset() { *this = RaiseDetector{}; }

bool RaiseDetector::feed(float ax, float ay, float az, uint32_t tMs) {
  if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(az)) {
    return false;
  }
  if (hasSample_ && elapsedMs(tMs, lastSampleMs_) > kRaiseStaleGapMs) {
    // A long hole in the stream: the gravity estimate is stale, start over
    // rather than report the catch-up as motion.
    gravity_.reset();
    timing_ = false;
    hasSample_ = false;
  }
  const float dtMs = hasSample_ ? static_cast<float>(elapsedMs(tMs, lastSampleMs_)) : 0.0f;
  // High-pass against the estimate from BEFORE this sample, then update it.
  const core::Vec3 before = gravity_.primed() ? gravity_.value() : core::Vec3{ax, ay, az};
  gravity_.update(ax, ay, az, dtMs, static_cast<float>(kRaiseGravityTauMs));
  hasSample_ = true;
  lastSampleMs_ = tMs;

  lastHighPassG_ = core::length(core::Vec3{ax - before.x, ay - before.y, az - before.z});
  if (lastHighPassG_ > peakHighPassG_) {
    peakHighPassG_ = lastHighPassG_;
  }
  if (lastHighPassG_ <= kRaiseG) {
    timing_ = false;
    return false;
  }
  if (!timing_) {
    timing_ = true;
    sinceMs_ = tMs;
    return false;
  }
  if (elapsedMs(tMs, sinceMs_) < kRaiseHoldMs) {
    return false;
  }
  if (hasFired_ && elapsedMs(tMs, lastFireMs_) < kRaiseRefractoryMs) {
    return false;
  }
  hasFired_ = true;
  lastFireMs_ = tMs;
  timing_ = false;
  return true;
}

}  // namespace lab::pager
