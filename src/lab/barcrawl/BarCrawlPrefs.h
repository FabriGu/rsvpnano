#pragma once

#include <Preferences.h>

#include "lab/barcrawl/core/BarCrawlDaily.h"
#include "lab/barcrawl/core/BarCrawlGame.h"

// Bar Crawl's preferences (NVS namespace "rsvp", prefix bc_). Every save
// returns false, with a Serial line, when NVS refused it; the screens say so.
namespace lab::barcrawl {

struct StoredState {
  Sensitivity sensitivity = Sensitivity::Med;
  DailyState daily;
  uint16_t runs = 0;  // completed runs of any kind, capped at UINT16_MAX
};

StoredState loadPrefs(Preferences &prefs);
bool saveSensitivity(Preferences &prefs, Sensitivity sensitivity);
bool saveDaily(Preferences &prefs, const DailyState &daily);
bool saveRuns(Preferences &prefs, uint16_t runs);

}  // namespace lab::barcrawl
