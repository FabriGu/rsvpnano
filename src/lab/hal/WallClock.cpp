#include "lab/hal/WallClock.h"

#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

#include "board/BoardImu.h"
#include "lab/core/ClockMath.h"
#include "platforms/waveshare_lcd_349/WaveshareLcd349.h"

namespace lab::clock {

namespace {

// PCF85063 registers.
constexpr uint8_t kControl1Reg = 0x00;
constexpr uint8_t kSecondsReg = 0x04;  // 0x04..0x0A: s, min, h, day, weekday, month, year
constexpr uint8_t kControl1Stop = 0x20;
constexpr uint8_t kControl1TwelveHour = 0x02;
constexpr uint8_t kAddress = WaveshareLcd349::RtcWiring::kAddress;

bool gRtcPresent = false;
int16_t gTzOffsetMinutes = 0;
bool gSyncStarted = false;

// The RTC shares Wire1 with the IMU; Board::Imu's register helpers take any
// device address on that bus.
bool readRtc(uint8_t reg, uint8_t *buffer, size_t length) {
  return Board::Imu::readRegisters(kAddress, reg, buffer, length);
}

bool writeRtc(uint8_t reg, uint8_t value) { return Board::Imu::writeRegister(kAddress, reg, value); }

}  // namespace

bool begin() {
  gRtcPresent = Board::Imu::probeAddress(kAddress);
  if (!gRtcPresent) {
    Serial.printf("[lab-clock] RTC not found at 0x%02X; dates unavailable until Set clock\n",
                  kAddress);
    return valid();
  }

  uint8_t registers[core::kRtcTimeRegisterCount] = {};
  if (!readRtc(kSecondsReg, registers, sizeof(registers))) {
    Serial.println("[lab-clock] RTC read failed; dates unavailable until Set clock");
    return valid();
  }

  core::DateTime dateTime;
  if (!core::decodeRtc(registers, dateTime)) {
    Serial.printf("[lab-clock] RTC time not valid (sec reg 0x%02X, year reg 0x%02X); use Lab > Set "
                  "clock\n",
                  registers[0], registers[6]);
    return valid();
  }

  timeval now = {};
  now.tv_sec = static_cast<time_t>(core::toEpoch(dateTime));
  if (settimeofday(&now, nullptr) != 0) {
    Serial.println("[lab-clock] settimeofday failed");
    return valid();
  }
  Serial.printf("[lab-clock] %04u-%02u-%02u %02u:%02u:%02u UTC from RTC\n", dateTime.year,
                dateTime.month, dateTime.day, dateTime.hour, dateTime.minute, dateTime.second);
  return valid();
}

bool rtcPresent() { return gRtcPresent; }

bool valid() { return static_cast<int64_t>(time(nullptr)) >= core::kClockMinValidEpoch; }

uint32_t epochUtc() { return valid() ? static_cast<uint32_t>(time(nullptr)) : 0u; }

bool setFromSystemTime() {
  if (!valid()) {
    Serial.println("[lab-clock] system time not valid; RTC not written");
    return false;
  }
  if (!gRtcPresent) {
    gRtcPresent = Board::Imu::probeAddress(kAddress);
  }
  if (!gRtcPresent) {
    Serial.println("[lab-clock] no RTC: the time will be lost at power off");
    return false;
  }

  uint8_t registers[core::kRtcTimeRegisterCount] = {};
  uint8_t control1 = 0;
  if (!core::encodeRtc(core::fromEpoch(epochUtc()), registers) ||
      !readRtc(kControl1Reg, &control1, 1)) {
    Serial.println("[lab-clock] RTC write aborted (control read failed)");
    return false;
  }

  // Stop the counter (and force 24-hour mode), write the seven registers, then
  // let it run again, so the write cannot straddle a seconds rollover.
  const uint8_t running = static_cast<uint8_t>(control1 & ~(kControl1Stop | kControl1TwelveHour));
  bool ok = writeRtc(kControl1Reg, static_cast<uint8_t>(running | kControl1Stop));
  for (size_t i = 0; ok && i < sizeof(registers); ++i) {
    ok = writeRtc(static_cast<uint8_t>(kSecondsReg + i), registers[i]);
  }
  // Always try to restart the counter, even after a failed write.
  ok = writeRtc(kControl1Reg, running) && ok;

  uint8_t check[core::kRtcTimeRegisterCount] = {};
  core::DateTime readBack;
  if (!ok || !readRtc(kSecondsReg, check, sizeof(check)) || !core::decodeRtc(check, readBack)) {
    Serial.println("[lab-clock] RTC write failed or did not read back");
    return false;
  }
  Serial.println("[lab-clock] RTC set from system time");
  return true;
}

int16_t tzOffsetMinutes() { return gTzOffsetMinutes; }

void setTzOffsetMinutes(int16_t minutes) { gTzOffsetMinutes = core::clampTzOffsetMinutes(minutes); }

int32_t localDayNumber() { return core::localDayNumber(epochUtc(), gTzOffsetMinutes); }

String formatLocal(bool withTime) {
  if (!valid()) {
    return String();
  }
  char buffer[24];
  core::formatLocal(epochUtc(), gTzOffsetMinutes, withTime, buffer, sizeof(buffer));
  return String(buffer);
}

void startNetworkSync() {
  // The system clock may already be valid from the RTC, so "valid" cannot tell
  // us that SNTP answered: watch the sync status instead.
  sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  gSyncStarted = true;
}

bool networkSyncDone() {
  return gSyncStarted && sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED && valid();
}

void stopNetworkSync() {
  if (gSyncStarted) {
    sntp_stop();
    gSyncStarted = false;
  }
}

}  // namespace lab::clock
