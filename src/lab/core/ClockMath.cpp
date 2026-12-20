#include "lab/core/ClockMath.h"

#include <cstdio>

namespace lab::core {

namespace {

constexpr uint32_t kSecondsPerDay = 86400u;

bool validBcd(uint8_t bcd) { return (bcd & 0x0F) <= 9 && (bcd >> 4) <= 9; }

uint8_t daysInMonth(uint16_t year, uint8_t month) {
  static constexpr uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) {
    return 0;
  }
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return (month == 2 && leap) ? 29 : kDays[month - 1];
}

// Floor division that is correct for negative numerators.
int64_t floorDiv(int64_t numerator, int64_t denominator) {
  int64_t quotient = numerator / denominator;
  if ((numerator % denominator != 0) && ((numerator < 0) != (denominator < 0))) {
    --quotient;
  }
  return quotient;
}

}  // namespace

uint8_t bcdToBin(uint8_t bcd) { return static_cast<uint8_t>((bcd >> 4) * 10 + (bcd & 0x0F)); }

uint8_t binToBcd(uint8_t value) {
  value = static_cast<uint8_t>(value % 100);
  return static_cast<uint8_t>(((value / 10) << 4) | (value % 10));
}

// Howard Hinnant's civil-date algorithms (public domain).
int32_t daysFromCivil(int32_t year, uint32_t month, uint32_t day) {
  year -= month <= 2 ? 1 : 0;
  const int32_t era = (year >= 0 ? year : year - 399) / 400;
  const uint32_t yearOfEra = static_cast<uint32_t>(year - era * 400);
  const uint32_t dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const uint32_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
  return era * 146097 + static_cast<int32_t>(dayOfEra) - 719468;
}

void civilFromDays(int32_t days, int32_t &year, uint32_t &month, uint32_t &day) {
  days += 719468;
  const int32_t era = (days >= 0 ? days : days - 146096) / 146097;
  const uint32_t dayOfEra = static_cast<uint32_t>(days - era * 146097);
  const uint32_t yearOfEra =
      (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
  const int32_t y = static_cast<int32_t>(yearOfEra) + era * 400;
  const uint32_t dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
  const uint32_t monthIndex = (5 * dayOfYear + 2) / 153;
  day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
  month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
  year = y + (month <= 2 ? 1 : 0);
}

uint32_t toEpoch(const DateTime &dateTime) {
  const int64_t days = daysFromCivil(dateTime.year, dateTime.month, dateTime.day);
  const int64_t seconds = days * kSecondsPerDay + dateTime.hour * 3600 + dateTime.minute * 60 +
                          dateTime.second;
  return seconds < 0 ? 0u : static_cast<uint32_t>(seconds);
}

DateTime fromEpoch(uint32_t epochUtc) {
  DateTime out;
  const int32_t days = static_cast<int32_t>(epochUtc / kSecondsPerDay);
  const uint32_t secondOfDay = epochUtc % kSecondsPerDay;
  int32_t year = 1970;
  uint32_t month = 1;
  uint32_t day = 1;
  civilFromDays(days, year, month, day);
  out.year = static_cast<uint16_t>(year);
  out.month = static_cast<uint8_t>(month);
  out.day = static_cast<uint8_t>(day);
  out.hour = static_cast<uint8_t>(secondOfDay / 3600);
  out.minute = static_cast<uint8_t>((secondOfDay % 3600) / 60);
  out.second = static_cast<uint8_t>(secondOfDay % 60);
  out.weekday = static_cast<uint8_t>((days + 4) % 7);
  return out;
}

bool decodeRtc(const uint8_t registers[kRtcTimeRegisterCount], DateTime &out) {
  if (registers == nullptr) {
    return false;
  }
  if ((registers[0] & kRtcOscillatorStopBit) != 0) {
    return false;  // the oscillator stopped at some point: the time is not trustworthy
  }

  const uint8_t secondBcd = registers[0] & 0x7F;
  const uint8_t minuteBcd = registers[1] & 0x7F;
  const uint8_t hourBcd = registers[2] & 0x3F;  // 24-hour mode
  const uint8_t dayBcd = registers[3] & 0x3F;
  const uint8_t monthBcd = registers[5] & 0x1F;
  const uint8_t yearBcd = registers[6];
  if (!validBcd(secondBcd) || !validBcd(minuteBcd) || !validBcd(hourBcd) || !validBcd(dayBcd) ||
      !validBcd(monthBcd) || !validBcd(yearBcd)) {
    return false;
  }

  DateTime value;
  value.second = bcdToBin(secondBcd);
  value.minute = bcdToBin(minuteBcd);
  value.hour = bcdToBin(hourBcd);
  value.day = bcdToBin(dayBcd);
  value.weekday = static_cast<uint8_t>(registers[4] & 0x07);
  value.month = bcdToBin(monthBcd);
  value.year = static_cast<uint16_t>(2000 + bcdToBin(yearBcd));

  if (value.year < kClockMinYear || value.year > kClockMaxYear) {
    return false;
  }
  if (value.second > 59 || value.minute > 59 || value.hour > 23 || value.month < 1 ||
      value.month > 12 || value.day < 1 || value.day > daysInMonth(value.year, value.month)) {
    return false;
  }

  out = value;
  return true;
}

bool encodeRtc(const DateTime &dateTime, uint8_t registers[kRtcTimeRegisterCount]) {
  if (registers == nullptr || dateTime.year < 2000 || dateTime.year > kClockMaxYear) {
    return false;
  }
  registers[0] = binToBcd(dateTime.second) & 0x7F;  // oscillator-stop flag clear
  registers[1] = binToBcd(dateTime.minute);
  registers[2] = binToBcd(dateTime.hour);
  registers[3] = binToBcd(dateTime.day);
  registers[4] = static_cast<uint8_t>(dateTime.weekday % 7);
  registers[5] = binToBcd(dateTime.month);
  registers[6] = binToBcd(static_cast<uint8_t>(dateTime.year - 2000));
  return true;
}

int32_t localDayNumber(uint32_t epochUtc, int16_t tzOffsetMinutes) {
  const int64_t local = static_cast<int64_t>(epochUtc) + static_cast<int64_t>(tzOffsetMinutes) * 60;
  return static_cast<int32_t>(floorDiv(local, kSecondsPerDay));
}

size_t formatLocal(uint32_t epochUtc, int16_t tzOffsetMinutes, bool withTime, char *out,
                   size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  const int64_t local = static_cast<int64_t>(epochUtc) + static_cast<int64_t>(tzOffsetMinutes) * 60;
  const DateTime value = fromEpoch(local < 0 ? 0u : static_cast<uint32_t>(local));
  int written = 0;
  if (withTime) {
    written = std::snprintf(out, size, "%04u-%02u-%02u %02u:%02u", static_cast<unsigned>(value.year),
                            static_cast<unsigned>(value.month), static_cast<unsigned>(value.day),
                            static_cast<unsigned>(value.hour), static_cast<unsigned>(value.minute));
  } else {
    written = std::snprintf(out, size, "%04u-%02u-%02u", static_cast<unsigned>(value.year),
                            static_cast<unsigned>(value.month), static_cast<unsigned>(value.day));
  }
  if (written < 0) {
    out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written) < size ? static_cast<size_t>(written) : size - 1;
}

int16_t clampTzOffsetMinutes(int32_t minutes) {
  if (minutes < kTzMinMinutes) {
    return kTzMinMinutes;
  }
  if (minutes > kTzMaxMinutes) {
    return kTzMaxMinutes;
  }
  return static_cast<int16_t>(minutes);
}

int16_t nextTzOffsetMinutes(int16_t minutes) {
  const int32_t next = static_cast<int32_t>(clampTzOffsetMinutes(minutes)) + 60;
  return next > kTzMaxMinutes ? kTzMinMinutes : static_cast<int16_t>(next);
}

size_t formatTzOffset(int16_t minutes, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  const int absolute = minutes < 0 ? -minutes : minutes;
  const int hours = absolute / 60;
  const int rest = absolute % 60;
  int written = 0;
  if (rest == 0) {
    written = std::snprintf(out, size, "UTC%c%d", minutes < 0 ? '-' : '+', hours);
  } else {
    written = std::snprintf(out, size, "UTC%c%d:%02d", minutes < 0 ? '-' : '+', hours, rest);
  }
  if (written < 0) {
    out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written) < size ? static_cast<size_t>(written) : size - 1;
}

}  // namespace lab::core
