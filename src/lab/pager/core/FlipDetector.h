#pragma once

#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

// Face-down do-not-disturb. Which way the IMU's Z axis points out of the
// screen is not known from the schematic, so it is learned: the first time the
// bar lies flat and still for kZLearnMs with the Pager open, the sign of az is
// stored as pref "pg_zsign" - but only if a tap on the screen, made while
// lying flat the same way up, proves that this is screen up. A bar left
// face-down for 5 s before anyone touched it learns nothing. Until then the
// detector never fires; the options list can forget the sign again.
class FlipDetector {
 public:
  enum class Event : uint8_t { None, FaceDown, FaceUp };

  // +1 or -1: the sign of az when the screen faces up. 0 = not calibrated.
  void configure(int8_t zSign);
  bool calibrated() const { return zSign_ != 0; }
  int8_t zSign() const { return zSign_; }
  bool faceDown() const { return faceDown_; }
  // Also restarts learning and forgets the last tap.
  void reset();

  // A tap on the screen, with the latest az: the screen faces the finger, so
  // when the bar is flat (|az| >= kZCalibrateMinG) the sign of az is "up".
  void noteTap(float az);

  // Feed every sample while !calibrated(). Returns +1 or -1 (the sign of az
  // with the screen up) once |az| >= kZCalibrateMinG and highPassG < kRaiseG / 2
  // have held, with the same sign, for kZLearnMs, and the last flat tap had
  // that sign too; 0 otherwise.
  int8_t learn(float az, float highPassG, uint32_t tMs);

  // Feed every new sample. Face-down is az * sign below -kFlipThresholdG for
  // kFlipHoldMs; face-up again is az * sign above -kFlipExitG for the same time.
  Event feed(float az, uint32_t nowMs);

 private:
  int8_t zSign_ = 0;
  bool faceDown_ = false;
  bool timing_ = false;
  uint32_t sinceMs_ = 0;
  int8_t learnSign_ = 0;  // 0: not in a flat-and-still stretch
  int8_t tapSign_ = 0;    // sign of az at the last flat tap, 0: none yet
  uint32_t learnSinceMs_ = 0;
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
