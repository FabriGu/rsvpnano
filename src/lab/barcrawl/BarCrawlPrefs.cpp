#include "lab/barcrawl/BarCrawlPrefs.h"

#include <Arduino.h>

namespace lab::barcrawl {

namespace {

// bc_best_ms (the raw best time of the first version) is no longer read: raw
// times across days are not comparable, so the best is kept against par.
constexpr const char *kPrefSens = "bc_sens";      // uchar 0..2: Low / Med / High
constexpr const char *kPrefDay = "bc_day";        // int: local day of the committed attempt
constexpr const char *kPrefDayMs = "bc_day_ms";   // uint: its time; 0 = DNF
constexpr const char *kPrefStreak = "bc_streak";  // ushort
constexpr const char *kPrefBestVp = "bc_best_vp"; // int: best ms against par
constexpr const char *kPrefRuns = "bc_runs";      // ushort: completed runs of any kind

bool logged(bool ok, const char *what) {
  if (!ok) {
    Serial.printf("[lab-barcrawl] could not save %s\n", what);
  }
  return ok;
}

}  // namespace

StoredState loadPrefs(Preferences &prefs) {
  StoredState state;
  state.sensitivity = sensitivityFromIndex(prefs.getUChar(kPrefSens, kDefaultSensitivity));
  state.daily.day = prefs.getInt(kPrefDay, kNoDay);
  state.daily.dayMs = prefs.getUInt(kPrefDayMs, 0);
  state.daily.streak = prefs.getUShort(kPrefStreak, 0);
  state.daily.bestVsParMs = prefs.getInt(kPrefBestVp, kNoBest);
  state.runs = prefs.getUShort(kPrefRuns, 0);
  return state;
}

bool saveSensitivity(Preferences &prefs, Sensitivity sensitivity) {
  return logged(prefs.putUChar(kPrefSens, static_cast<uint8_t>(sensitivity)) != 0, kPrefSens);
}

bool saveDaily(Preferences &prefs, const DailyState &daily) {
  bool ok = prefs.putInt(kPrefDay, daily.day) != 0;
  ok = prefs.putUInt(kPrefDayMs, daily.dayMs) != 0 && ok;
  ok = prefs.putUShort(kPrefStreak, daily.streak) != 0 && ok;
  ok = prefs.putInt(kPrefBestVp, daily.bestVsParMs) != 0 && ok;
  return logged(ok, "the daily");
}

bool saveRuns(Preferences &prefs, uint16_t runs) {
  return logged(prefs.putUShort(kPrefRuns, runs) != 0, kPrefRuns);
}

}  // namespace lab::barcrawl
