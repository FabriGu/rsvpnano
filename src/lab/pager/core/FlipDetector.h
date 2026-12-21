#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

// Face-down do-not-disturb. Which way the IMU's Z axis points out of the
// screen is not known from the schematic, so it is learned once (the user lays
// the bar flat, screen up, and taps) and stored as pref "pg_zsign". Until then
// the detector never fires.
class FlipDetector {
 public:
  enum class Event : uint8_t { None, FaceDown, FaceUp };

  // +1 or -1: the sign of az when the screen faces up. 0 = not calibrated.
  void configure(int8_t zSign);
  bool calibrated() const { return zSign_ != 0; }
  int8_t zSign() const { return zSign_; }
  bool faceDown() const { return faceDown_; }
  void reset();

  // Feed every new sample. Face-down is az * sign below -kFlipThresholdG for
  // kFlipHoldMs; face-up again is az * sign above -kFlipExitG for the same time.
  Event feed(float az, uint32_t nowMs);

  // The sign to store when the bar lies flat with the screen up: +1 / -1, or 0
  // when |az| is below kZCalibrateMinG (not flat enough to trust).
  static int8_t signFromFlat(float az);

 private:
  int8_t zSign_ = 0;
  bool faceDown_ = false;
  bool timing_ = false;
  uint32_t sinceMs_ = 0;
};

// A pick-up: acceleration minus a slow gravity estimate stays above kRaiseG
// for kRaiseHoldMs. One knock on the desk is too short to count.
class RaiseDetector {
 public:
  void reset();
  // Feed every new sample (g, sample time in ms). True when a pick-up is seen;
  // then quiet for kRaiseRefractoryMs.
  bool feed(float ax, float ay, float az, uint32_t tMs);
  // The last high-passed magnitude in g, for /debug.
  float lastHighPassG() const { return lastHighPassG_; }
  // The largest high-passed magnitude since the last call, for /debug: the
  // number to compare with kRaiseG after a real pick-up. Resets it.
  float takePeakHighPassG() {
    const float peak = peakHighPassG_;
    peakHighPassG_ = 0.0f;
    return peak;
  }

 private:
  core::GravityFilter gravity_;
  bool hasSample_ = false;
  bool timing_ = false;
  bool hasFired_ = false;
  uint32_t lastSampleMs_ = 0;
  uint32_t sinceMs_ = 0;
  uint32_t lastFireMs_ = 0;
  float lastHighPassG_ = 0.0f;
  float peakHighPassG_ = 0.0f;
};

}  // namespace lab::pager
