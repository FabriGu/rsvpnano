#pragma once

#include <cstddef>
#include <cstdint>

namespace lab::core {

// The firmware was written in 2026; an RTC reporting an earlier year has lost
// its time (flat battery), and the PCF85063 cannot count past 2099.
constexpr uint16_t kClockMinYear = 2026;
constexpr uint16_t kClockMaxYear = 2099;
// 2026-01-01T00:00:00Z. Any epoch below this is "clock not set".
constexpr uint32_t kClockMinValidEpoch = 1767225600u;

// PCF85063 time registers 0x04..0x0A, in order.
constexpr size_t kRtcTimeRegisterCount = 7;
constexpr uint8_t kRtcOscillatorStopBit = 0x80;  // bit 7 of the seconds register

struct DateTime {
  uint16_t year = 1970;
  uint8_t month = 1;    // 1..12
  uint8_t day = 1;      // 1..31
  uint8_t hour = 0;     // 0..23
  uint8_t minute = 0;
  uint8_t second = 0;
  uint8_t weekday = 4;  // 0 = Sunday; 1970-01-01 was a Thursday
};

uint8_t bcdToBin(uint8_t bcd);
uint8_t binToBcd(uint8_t value);

// Days since 1970-01-01 for a proleptic Gregorian date, and back.
int32_t daysFromCivil(int32_t year, uint32_t month, uint32_t day);
void civilFromDays(int32_t days, int32_t &year, uint32_t &month, uint32_t &day);

uint32_t toEpoch(const DateTime &dateTime);
DateTime fromEpoch(uint32_t epochUtc);

// Decodes the seven BCD registers. Returns false (clock not trustworthy) when
// the oscillator-stop flag is set, a field is out of range, or the year is
// outside kClockMinYear..kClockMaxYear.
bool decodeRtc(const uint8_t registers[kRtcTimeRegisterCount], DateTime &out);

// Encodes a date for the seven registers; the oscillator-stop flag is written
// clear. Returns false when the year cannot be stored (outside 2000..2099).
bool encodeRtc(const DateTime &dateTime, uint8_t registers[kRtcTimeRegisterCount]);

// Local calendar day number (days since 1970-01-01 in the given time zone).
// Consecutive local days differ by exactly 1, across month and year ends.
int32_t localDayNumber(uint32_t epochUtc, int16_t tzOffsetMinutes);

// "2026-12-20" (withTime false) or "2026-12-20 14:05" in the given time zone.
// Always NUL-terminates when size > 0; returns the length written.
size_t formatLocal(uint32_t epochUtc, int16_t tzOffsetMinutes, bool withTime, char *out,
                   size_t size);

// Time-zone row of the Lab menu: one tap adds an hour, wrapping +14 h to -12 h.
constexpr int16_t kTzMinMinutes = -12 * 60;
constexpr int16_t kTzMaxMinutes = 14 * 60;
int16_t clampTzOffsetMinutes(int32_t minutes);
int16_t nextTzOffsetMinutes(int16_t minutes);
// "UTC+1", "UTC-5", "UTC+0", "UTC+5:30".
size_t formatTzOffset(int16_t minutes, char *out, size_t size);

}  // namespace lab::core
