#pragma once

#include <cstdint>

// The daily loop's bookkeeping and the session ghost. Arduino-free; the mode
// loads and saves DailyState through preferences (bc_day, bc_day_ms,
// bc_streak, bc_best_ms).
namespace lab::barcrawl {

constexpr int32_t kNoDay = -1;  // no daily run stored yet

struct DailyState {
  int32_t day = kNoDay;   // local day number of the last scored run
  uint32_t dayMs = 0;     // its time
  uint16_t streak = 0;    // consecutive days ending at `day`
  uint32_t bestMs = 0;    // best scored run ever; 0 = none
};

struct DailyOutcome {
  bool scored = false;   // this run became the day's result
  bool newBest = false;  // and beat the all-time best
};

// Corridor k of a day's run is generate(dailySeed(day) + k, k).
constexpr uint32_t dailySeed(int32_t day) { return static_cast<uint32_t>(day) * 16u; }

// A practice seed from any entropy (micros()). The top bit keeps it clear of
// every daily seed; the low four bits are left for the corridor index.
constexpr uint32_t practiceSeed(uint32_t entropy) {
  return ((entropy * 2654435761u) & 0x7FFFFFF0u) | 0x80000000u;
}

// The stored day can be ahead of today: the local day number moves back when
// the Lab's "Time zone" row is corrected or travelled west with (UTC-12 to
// UTC+14: at most this many days), and when Set clock fixes an RTC that ran
// ahead. Such a run still counts: those corridors were scored and the streak
// stands. A day further ahead than a zone change can explain is a clock that
// was simply wrong; it must not lock the daily until that date arrives.
constexpr int32_t kMaxDaysAhead = 2;

// True when the stored scored run is on `today` or on a day just ahead of it.
inline bool scoredTodayOrAhead(const DailyState &state, int32_t today) {
  return state.day != kNoDay && state.day >= today && state.day <= today + kMaxDaysAhead;
}

// True when today's scored run is still to be played.
inline bool dailyAvailable(const DailyState &state, int32_t today) {
  return today != kNoDay && !scoredTodayOrAhead(state, today);
}

// The streak as of today: broken (0) once a whole day has been missed.
inline uint16_t currentStreak(const DailyState &state, int32_t today) {
  if (state.day == kNoDay || today == kNoDay) {
    return 0;
  }
  return (state.day == today - 1 || scoredTodayOrAhead(state, today)) ? state.streak : 0;
}

// Call when a run that started as today's daily is completed. Only the first
// one of a day scores: the streak grows when the previous scored day was
// yesterday and restarts at 1 otherwise; a second run changes nothing.
inline DailyOutcome recordDailyRun(DailyState &state, int32_t today, uint32_t runMs) {
  DailyOutcome outcome;
  if (!dailyAvailable(state, today)) {
    return outcome;
  }
  const bool yesterday = state.day != kNoDay && state.day == today - 1;
  if (!yesterday) {
    state.streak = 1;
  } else if (state.streak < 0xFFFFu) {
    ++state.streak;
  }
  state.day = today;
  state.dayMs = runMs;
  outcome.scored = true;
  if (state.bestMs == 0 || runMs < state.bestMs) {
    state.bestMs = runMs;
    outcome.newBest = true;
  }
  return outcome;
}

}  // namespace lab::barcrawl
