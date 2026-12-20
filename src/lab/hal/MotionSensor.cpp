#include "lab/hal/MotionSensor.h"

#include <cstring>

#include "board/BoardImu.h"
#include "lab/core/MotionMath.h"

namespace lab {

namespace {

// QMI8658 registers (same values FocusTimer.cpp uses).
constexpr uint8_t kWhoAmIReg = 0x00;
constexpr uint8_t kCtrl1Reg = 0x02;
constexpr uint8_t kCtrl2Reg = 0x03;
constexpr uint8_t kCtrl3Reg = 0x04;
constexpr uint8_t kCtrl5Reg = 0x06;
constexpr uint8_t kCtrl7Reg = 0x08;
constexpr uint8_t kCtrl8Reg = 0x09;
constexpr uint8_t kAccelStartReg = 0x35;  // 6 bytes accel, then 6 bytes gyro from 0x3B
constexpr uint8_t kWhoAmIValue = 0x05;
constexpr uint8_t kFallbackAddress = 0x6A;
constexpr uint8_t kCtrl7AccelEnable = 0x01;
constexpr uint8_t kCtrl7GyroEnable = 0x02;
constexpr uint8_t kCtrl2Accel4g125Hz = 0x16;  // exactly what FocusTimer writes
constexpr uint8_t kCtrl3Gyro1024dps224Hz = 0x65;
constexpr size_t kAccelBytes = 6;
constexpr size_t kAccelGyroBytes = 12;

int16_t readLe16(const uint8_t *bytes) {
  return static_cast<int16_t>((static_cast<uint16_t>(bytes[1]) << 8) | bytes[0]);
}

}  // namespace

MotionSensor &MotionSensor::instance() {
  static MotionSensor sensor;
  return sensor;
}

bool MotionSensor::updateRegister(uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t current = 0;
  if (!Board::Imu::readRegister(address_, reg, current)) {
    return false;
  }
  current = static_cast<uint8_t>((current & static_cast<uint8_t>(~mask)) | (value & mask));
  return Board::Imu::writeRegister(address_, reg, current);
}

// The same register writes as FocusTimer::initImu, minus the soft reset, so a
// running focus timer (or a gyro another mode enabled) is not disturbed.
bool MotionSensor::configureAccelerometer() {
  return updateRegister(kCtrl1Reg, 0x40, 0x40) &&
         Board::Imu::writeRegister(address_, kCtrl8Reg, 0x80) &&
         Board::Imu::writeRegister(address_, kCtrl2Reg, kCtrl2Accel4g125Hz) &&
         updateRegister(kCtrl5Reg, 0x07, 0x07) &&
         updateRegister(kCtrl7Reg, kCtrl7AccelEnable, kCtrl7AccelEnable);
}

bool MotionSensor::begin() {
  if (!Board::Imu::available()) {
    available_ = false;
    Serial.println("[lab-imu] no IMU on this board profile");
    return false;
  }

  if (!available_) {
    const uint8_t candidates[] = {Board::Imu::address(), kFallbackAddress};
    bool found = false;
    for (size_t i = 0; i < sizeof(candidates); ++i) {
      if (i > 0 && candidates[i] == candidates[0]) {
        continue;
      }
      uint8_t whoAmI = 0;
      if (!Board::Imu::probeAddress(candidates[i]) ||
          !Board::Imu::readRegister(candidates[i], kWhoAmIReg, whoAmI) || whoAmI != kWhoAmIValue) {
        continue;
      }
      address_ = candidates[i];
      found = true;
      break;
    }
    if (!found) {
      Serial.printf("[lab-imu] QMI8658 not found at 0x%02X or 0x%02X\n", Board::Imu::address(),
                    kFallbackAddress);
      return false;
    }
  }

  uint8_t ctrl7 = 0;
  if (!Board::Imu::readRegister(address_, kCtrl7Reg, ctrl7)) {
    available_ = false;
    gyroOn_ = false;
    Serial.println("[lab-imu] CTRL7 read failed");
    return false;
  }
  if ((ctrl7 & kCtrl7AccelEnable) == 0) {
    // FocusTimer normally did this at boot; do it here only if it did not.
    if (!configureAccelerometer()) {
      available_ = false;
      gyroOn_ = false;
      Serial.println("[lab-imu] accelerometer configuration failed");
      return false;
    }
    Serial.println("[lab-imu] accelerometer configured (was off)");
    ctrl7 = static_cast<uint8_t>(ctrl7 | kCtrl7AccelEnable);
  }

  if (!available_) {
    Serial.printf("[lab-imu] ready addr=0x%02X ctrl7=0x%02X\n", address_, ctrl7);
  }
  available_ = true;
  // A soft reset elsewhere (FocusTimer re-init) silently turns the gyro off.
  gyroOn_ = gyroOn_ && (ctrl7 & kCtrl7GyroEnable) != 0;
  consecutiveFailures_ = 0;
  inBackoff_ = false;
  return true;
}

bool MotionSensor::poll(uint32_t nowMs, MotionSample &out) {
  if (!available_) {
    return false;
  }
  if (inBackoff_) {
    if (static_cast<int32_t>(nowMs - backoffUntilMs_) < 0) {
      return false;
    }
    inBackoff_ = false;
  }
  if (nowMs - lastPollMs_ < kSamplePeriodMs) {
    return false;
  }
  lastPollMs_ = nowMs;

  uint8_t raw[kAccelGyroBytes] = {};
  const size_t length = gyroOn_ ? kAccelGyroBytes : kAccelBytes;
  if (!Board::Imu::readRegisters(address_, kAccelStartReg, raw, length)) {
    if (++consecutiveFailures_ >= kMaxConsecutiveFailures) {
      consecutiveFailures_ = 0;
      inBackoff_ = true;
      backoffUntilMs_ = nowMs + kFailureBackoffMs;
      measuredRateHz_ = 0.0f;
      rateWindowCount_ = 0;
      rateWindowStartMs_ = backoffUntilMs_;
      Serial.printf("[lab-imu] %u read failures; pausing %lu ms\n",
                    static_cast<unsigned>(kMaxConsecutiveFailures),
                    static_cast<unsigned long>(kFailureBackoffMs));
    }
    return false;
  }
  consecutiveFailures_ = 0;

  // The chip keeps handing back the last conversion until a new one is ready.
  const bool duplicate = hasLastRaw_ && std::memcmp(raw, lastRaw_, length) == 0;
  if (duplicate && nowMs - lastNewSampleMs_ < kDuplicateTimeoutMs) {
    return false;
  }
  std::memcpy(lastRaw_, raw, sizeof(lastRaw_));
  hasLastRaw_ = true;
  lastNewSampleMs_ = nowMs;

  out.ax = readLe16(raw + 0) * kAccelGPerLsb;
  out.ay = readLe16(raw + 2) * kAccelGPerLsb;
  out.az = readLe16(raw + 4) * kAccelGPerLsb;
  out.hasGyro = gyroOn_;
  if (gyroOn_) {
    out.gx = readLe16(raw + 6) * kGyroDpsPerLsb;
    out.gy = readLe16(raw + 8) * kGyroDpsPerLsb;
    out.gz = readLe16(raw + 10) * kGyroDpsPerLsb;
  } else {
    out.gx = out.gy = out.gz = 0.0f;
  }
  out.tMs = nowMs;
  out.tUs = micros();

  ++rateWindowCount_;
  const uint32_t windowMs = nowMs - rateWindowStartMs_;
  if (windowMs >= 1000) {
    measuredRateHz_ = static_cast<float>(rateWindowCount_) * 1000.0f / static_cast<float>(windowMs);
    rateWindowCount_ = 0;
    rateWindowStartMs_ = nowMs;
  }
  return true;
}

bool MotionSensor::enableGyro() {
  if (!begin()) {
    return false;
  }
  if (gyroOn_) {
    return true;
  }

  // CTRL3 = +/-1024 dps at 224 Hz (32 LSB per dps); CTRL7 bit 1 by
  // read-modify-write so the accelerometer bit is never dropped.
  uint8_t ctrl7 = 0;
  if (!Board::Imu::writeRegister(address_, kCtrl3Reg, kCtrl3Gyro1024dps224Hz) ||
      !updateRegister(kCtrl7Reg, kCtrl7GyroEnable, kCtrl7GyroEnable) ||
      !Board::Imu::readRegister(address_, kCtrl7Reg, ctrl7) || (ctrl7 & kCtrl7GyroEnable) == 0) {
    Serial.printf("[lab-imu] gyro enable refused (ctrl7=0x%02X)\n", ctrl7);
    updateRegister(kCtrl7Reg, kCtrl7GyroEnable, 0);
    return false;
  }
  delay(kGyroSettleMs);

  // A dead gyro reads the same value forever; a live one always has noise.
  uint8_t first[kAccelBytes] = {};
  bool anyDifferent = false;
  bool anyRead = false;
  for (uint8_t i = 0; i < kGyroStuckSamples; ++i) {
    uint8_t raw[kAccelGyroBytes] = {};
    if (Board::Imu::readRegisters(address_, kAccelStartReg, raw, sizeof(raw))) {
      if (!anyRead) {
        std::memcpy(first, raw + kAccelBytes, sizeof(first));
        anyRead = true;
      } else if (std::memcmp(first, raw + kAccelBytes, sizeof(first)) != 0) {
        anyDifferent = true;
        break;
      }
    }
    delay(5);
  }
  if (!anyDifferent) {
    Serial.println(anyRead ? "[lab-imu] gyro output stuck; leaving it off"
                           : "[lab-imu] gyro read failed; leaving it off");
    updateRegister(kCtrl7Reg, kCtrl7GyroEnable, 0);
    return false;
  }

  gyroOn_ = true;
  hasLastRaw_ = false;
  Serial.println("[lab-imu] gyro on (+/-1024 dps, 224 Hz)");
  return true;
}

void MotionSensor::disableGyro() {
  if (!gyroOn_) {
    return;
  }
  gyroOn_ = false;
  hasLastRaw_ = false;
  if (!updateRegister(kCtrl7Reg, kCtrl7GyroEnable, 0)) {
    Serial.println("[lab-imu] gyro disable write failed");
    return;
  }
  Serial.println("[lab-imu] gyro off");
}

float longAxisG(const MotionSample &sample, Board::UiOrientation orientation, bool flip) {
  return core::longAxisG(sample.ax, orientation == Board::UiOrientation::LandscapeFlipped, flip);
}

}  // namespace lab
