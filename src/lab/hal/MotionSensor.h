#pragma once

#include <Arduino.h>

#include "board/BoardTypes.h"

namespace lab {

// One IMU reading. Accelerometer in g, gyroscope in degrees per second.
struct MotionSample {
  float ax = 0.0f;
  float ay = 0.0f;
  float az = 0.0f;
  float gx = 0.0f;
  float gy = 0.0f;
  float gz = 0.0f;
  bool hasGyro = false;
  uint32_t tMs = 0;  // millis() when the sample was read
  uint32_t tUs = 0;  // micros() when the sample was read (for integration)
};

// The Lab's shared view of the QMI8658. FocusTimer keeps its own private copy
// of the accelerometer code; this class never soft-resets the chip, so the two
// can coexist. Main loop only: nothing else may touch Wire1 from another task.
class MotionSensor {
 public:
  // The accelerometer runs at 125 Hz; polling faster only returns duplicates.
  static constexpr uint32_t kSamplePeriodMs = 8;
  // An unchanged raw reading is treated as "no new sample" for this long, then
  // passed on anyway so a perfectly still device still reports.
  static constexpr uint32_t kDuplicateTimeoutMs = 100;
  static constexpr uint8_t kMaxConsecutiveFailures = 3;
  static constexpr uint32_t kFailureBackoffMs = 2000;
  static constexpr uint32_t kGyroSettleMs = 150;
  static constexpr uint8_t kGyroStuckSamples = 20;
  static constexpr float kAccelGPerLsb = 4.0f / 32768.0f;   // +/-4 g
  static constexpr float kGyroDpsPerLsb = 1.0f / 32.0f;     // +/-1024 dps

  static MotionSensor &instance();

  // Finds the chip and makes sure the accelerometer is running. Safe to call
  // on every mode entry. Returns false when there is no IMU (message on Serial).
  bool begin();

  // True only when `out` holds a NEW sample. Call every loop.
  bool poll(uint32_t nowMs, MotionSample &out);

  // Turns the gyroscope on (blocks about 250 ms). Returns false, with the gyro
  // left off, when the chip refuses or its output is stuck.
  bool enableGyro();
  void disableGyro();

  bool available() const { return available_; }
  bool gyroAvailable() const { return gyroOn_; }
  uint8_t address() const { return address_; }
  // New samples per second actually delivered by poll(), over the last second.
  float measuredRateHz() const { return measuredRateHz_; }

 private:
  MotionSensor() = default;
  bool updateRegister(uint8_t reg, uint8_t mask, uint8_t value);
  bool configureAccelerometer();

  bool available_ = false;
  bool gyroOn_ = false;
  uint8_t address_ = 0;
  uint32_t lastPollMs_ = 0;
  uint32_t lastNewSampleMs_ = 0;
  uint32_t backoffUntilMs_ = 0;
  bool inBackoff_ = false;
  uint8_t consecutiveFailures_ = 0;
  uint8_t lastRaw_[12] = {};
  bool hasLastRaw_ = false;
  uint32_t rateWindowStartMs_ = 0;
  uint16_t rateWindowCount_ = 0;
  float measuredRateHz_ = 0.0f;
};

// Gravity component toward +logical-x in g: what "downhill along the bar"
// means on screen. `flip` is pref lab_xflip (set in Lab > Motion check). The
// sign derivation lives in lab/core/MotionMath.h (longAxisSign).
float longAxisG(const MotionSample &sample, Board::UiOrientation orientation, bool flip);

}  // namespace lab
