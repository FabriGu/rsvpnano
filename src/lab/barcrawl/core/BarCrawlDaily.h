#pragma once

#include <climits>
#include <cstdint>

#include "lab/barcrawl/core/CorridorGen.h"

// The daily loop's bookkeeping. Arduino-free; the mode loads and saves
// DailyState through preferences (bc_day, bc_day_ms, bc_streak, bc_best_vp).
//
// The day's attempt is committed when it STARTS (startDailyRun): quitting or
// dying out of a bad corridor cannot buy a retry. An abandoned attempt stays
// DNF (dayMs 0), and the streak counts the day you showed up.
namespace lab::barcrawl {

constexpr int32_t kNoDay = -1;          // no daily run stored yet
constexpr int32_t kNoBest = INT32_MAX;  // no run against a par yet

struct DailyState {
  int32_t day = kNoDay;          // local day number of the last committed attempt
  uint32_t dayMs = 0;            // its time; 0 = DNF (or still running)
  uint16_t streak = 0;           // consecutive days ending at `day`
  int32_t bestVsParMs = kNoBest; // best (run - par) ever; raw times differ by day
};

struct DailyOutcome {
  bool scored = false;   // this run became the day's result
  bool newBest = false;  // and beat the best time against par
};

// Corridor k of a day's run is generate(dailySeed(day) + k, k, twistForDay(day)).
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

// True when today's attempt was committed and never finished.
inline bool dnfToday(const DailyState &state, int32_t today) {
  return today != kNoDay && state.day == today && state.dayMs == 0;
}

// True when today's attempt was committed and finished: dayMs is today's time.
// False for a stored day ahead of today (its corridors and par differ).
inline bool scoredToday(const DailyState &state, int32_t today) {
  return today != kNoDay && state.day == today && state.dayMs != 0;
}

// Commits today's attempt as the run starts. The streak grows when the last
// committed day was yesterday and restarts at 1 otherwise. Does nothing when
// today's attempt is already used (dailyAvailable is false).
inline void startDailyRun(DailyState &state, int32_t today) {
  if (!dailyAvailable(state, today)) {
    return;
  }
  const bool yesterday = state.day != kNoDay && state.day == today - 1;
  if (!yesterday) {
    state.streak = 1;
  } else if (state.streak < 0xFFFFu) {
    ++state.streak;
  }
  state.day = today;
  state.dayMs = 0;
}

// Scores the committed attempt of `day` (the day the run started, so a run
// across midnight still counts). Only once: a second finish changes nothing.
// parMs 0 means no par that day: the time is kept, the best is not touched.
inline DailyOutcome finishDailyRun(DailyState &state, int32_t day, uint32_t runMs,
                                   uint32_t parMs) {
  DailyOutcome outcome;
  if (day == kNoDay || state.day != day || state.dayMs != 0) {
    return outcome;
  }
  state.dayMs = runMs > 0 ? runMs : 1;
  outcome.scored = true;
  if (parMs > 0) {
    const int32_t vsPar = static_cast<int32_t>(runMs) - static_cast<int32_t>(parMs);
    if (vsPar < state.bestVsParMs) {
      state.bestVsParMs = vsPar;
      outcome.newBest = true;
    }
  }
  return outcome;
}

// What the start gate begins. No clock, or the free first run (no run ever
// completed and no daily ever committed): random practice, no twist. Today's
// attempt still open: the scored daily on today's seed and twist (the caller
// commits it with startDailyRun before the first frame). Otherwise practice on
// today's corridors, against the session ghost.
struct RunPlan {
  uint32_t seed = 0;
  Twist twist = Twist::None;
  bool scored = false;
  bool onDailySeed = false;
};

inline RunPlan planRun(const DailyState &state, uint16_t completedRuns, int32_t today,
                       uint32_t entropy) {
  RunPlan plan;
  if (today == kNoDay || (completedRuns == 0 && state.day == kNoDay)) {
    plan.seed = practiceSeed(entropy);
    return plan;
  }
  plan.seed = dailySeed(today);
  plan.twist = twistForDay(today);
  plan.onDailySeed = true;
  plan.scored = dailyAvailable(state, today);
  return plan;
}

}  // namespace lab::barcrawl
