#pragma once

#include <Arduino.h>

// Wall-clock time for the Lab: the PCF85063 RTC seeds the system clock at boot
// and "Lab > Set clock (Wi-Fi)" sets both from SNTP. Main loop only.
//
// When the RTC is missing or has lost its time, valid() is false and consumers
// must degrade visibly (no dates, no daily run) rather than show a wrong date.
namespace lab::clock {

// Reads the RTC once (called from App::begin). Returns valid().
bool begin();
// The RTC chip answered on the bus (it may still hold no valid time).
bool rtcPresent();
// The system clock holds a plausible time (2026 or later).
bool valid();
// Seconds since 1970 UTC, or 0 when !valid().
uint32_t epochUtc();

// Writes the current system time into the RTC. False (with a Serial message)
// when the system time is not valid or the chip does not take it.
bool setFromSystemTime();

// Minutes east of UTC (pref lab_tz_min; the App loads and saves it).
int16_t tzOffsetMinutes();
void setTzOffsetMinutes(int16_t minutes);

// Days since 1970-01-01 in local time; consecutive local days differ by 1.
// Only meaningful when valid().
int32_t localDayNumber();
// "2026-12-20" or "2026-12-20 14:05" local time; "" when !valid().
String formatLocal(bool withTime);

// SNTP, for "Set clock". Wi-Fi must already be connected.
void startNetworkSync();
// True once a fresh SNTP answer has set the system clock since
// startNetworkSync().
bool networkSyncDone();
void stopNetworkSync();

}  // namespace lab::clock
