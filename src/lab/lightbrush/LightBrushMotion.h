#pragma once

#include <Arduino.h>

#include "lab/core/MotionMath.h"
#include "lab/hal/MotionSensor.h"
#include "lab/lightbrush/core/LightBrushTuning.h"
#include "lab/lightbrush/core/SlitLayout.h"
#include "lab/lightbrush/core/StillnessWindow.h"

namespace lab::lightbrush {

// The IMU side of a take: the gravity filter (which end is up, and the axis
// the yaw is measured about), the stillness window the gyro bias comes from,
// and when the last gyro sample arrived. Main loop only.
class BrushMotion {
 public:
  // Starts the IMU and its gyro (a no-op when both already run). imuOk says
  // whether the chip answered; the result whether the gyro runs.
  static bool startGyro(bool &imuOk) {
    MotionSensor &sensor = MotionSensor::instance();
    imuOk = sensor.begin();
    return imuOk && sensor.enableGyro();
  }

  void reset(uint32_t nowMs) {
    gravity_.reset();
    haveSample_ = false;
    lastGyroMs_ = nowMs;
  }
  void restartStillness(uint32_t windowMs) { stillness_.reset(windowMs); }
  // Treat now as fresh (after a loop stall nothing was polled).
  void markFresh(uint32_t nowMs) { lastGyroMs_ = nowMs; }
  bool gyroStale(uint32_t nowMs) const { return nowMs - lastGyroMs_ > kSampleStaleMs; }

  // True when `out` holds a new sample with gyro data.
  bool poll(uint32_t nowMs, MotionSample &out) {
    if (!MotionSensor::instance().poll(nowMs, out)) {
      return false;
    }
    const float dtMs = haveSample_ ? static_cast<float>(out.tMs - lastSampleMs_) : 0.0f;
    lastSampleMs_ = out.tMs;
    haveSample_ = true;
    gravity_.update(out.ax, out.ay, out.az, dtMs, kGravityTauMs);
    if (!out.hasGyro) {
      return false;
    }
    lastGyroMs_ = out.tMs;
    stillness_.feed(out.gx, out.gy, out.gz, out.tMs);
    return true;
  }

  // Still enough for the window mean to be the bias, with a sane gravity.
  bool readyForBias() const {
    const float g = core::length(gravity_.value());
    return stillness_.still() && gravity_.primed() && g >= kGravityMinG && g <= kGravityMaxG;
  }
  core::Vec3 bias() const { return stillness_.mean(); }
  core::Vec3 gravityUnit() const { return core::normalized(gravity_.value()); }
  // The Serial line for a refused bias: by how much the bar was moving.
  void logStillness(const char *what) const {
    Serial.printf("[lab-brush] %s: spread %.1f dps, drift %.1f dps over %d samples\n", what,
                  stillness_.spreadDps(), stillness_.driftDps(), stillness_.count());
  }

  // Which end is up now, or `last` when that is not clear.
  bool topAtHighX(Board::UiOrientation orientation, bool axisFlip, bool last) const {
    if (!gravity_.primed()) {
      return last;
    }
    MotionSample sample;
    sample.ax = gravity_.value().x;
    sample.ay = gravity_.value().y;
    sample.az = gravity_.value().z;
    return senseTopAtHighX(longAxisG(sample, orientation, axisFlip), last);
  }

 private:
  core::GravityFilter gravity_;
  StillnessWindow stillness_;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastGyroMs_ = 0;
  bool haveSample_ = false;
};

}  // namespace lab::lightbrush
