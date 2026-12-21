#pragma once

#include <cstdint>

#include "lab/barcrawl/core/BarCrawlTuning.h"

namespace lab::barcrawl {

enum class HazardKind : uint8_t { Boulder, Walker, Lava };

// The day's variation: the same difficulty knobs, multiplied (BarCrawlTuning.h).
enum class Twist : uint8_t { None, FastCollapse, FastSaws, LongLava, LongRun };

// The weekday of a local day number, 0 = SUN. Day 0 (1970-01-01) was a Thursday.
constexpr int weekdayOf(int32_t day) { return static_cast<int>(((day + 4) % 7 + 7) % 7); }
// SUN LongRun, MON None, TUE FastCollapse, WED None, THU FastSaws, FRI None, SAT LongLava.
Twist twistForDay(int32_t day);
// "PLAIN", "FAST COLLAPSE", "FAST SAWS", "LONG LAVA", "7 CORRIDORS".
const char *twistName(Twist twist);
// "SUN" .. "SAT".
const char *weekdayName(int32_t day);

struct Hazard {
  HazardKind kind = HazardKind::Boulder;
  int16_t left = 0;      // left edge, px
  int16_t w = 0;         // width, px
  uint16_t phaseMs = 0;  // lava only: where in its cycle it is when the corridor starts
};

// One corridor: its hazards, left to right, and the difficulty numbers for its
// index. Plain data, fixed size.
struct Corridor {
  uint32_t seed = 0;
  uint8_t index = 0;
  uint8_t hazardCount = 0;
  Hazard hazards[kMaxEntities] = {};
  uint16_t lavaOffMs = kLavaOffBaseMs;
  uint16_t lavaWarnMs = kLavaWarnMs;
  uint16_t lavaOnMs = kLavaOnBaseMs;
  float walkerSpeedPxS = kWalkerBaseSpeedPxS;
  float collapseSpeedPxS = kCollapseBaseSpeedPxS;

  uint32_t lavaPeriodMs() const {
    return static_cast<uint32_t>(lavaOffMs) + lavaWarnMs + lavaOnMs;
  }
};

enum class LavaState : uint8_t { Off, Warn, Live };

struct LavaPhase {
  LavaState state = LavaState::Off;
  uint32_t msUntilLive = 0;  // 0 while live
};

// Where a lava with this start phase is, corridorMs into the corridor. The
// cycle is off -> warn -> live.
LavaPhase lavaPhaseAt(const Corridor &corridor, uint16_t phaseMs, uint32_t corridorMs);

// Widest lava the generator may make for an off phase of offMs.
int lavaMaxWidthFor(uint16_t offMs);

// Sets the per-index numbers (lava timing, walker and collapse speed), then
// applies the twist's factor.
void applyDifficulty(Corridor &corridor, uint8_t corridorIndex, Twist twist = Twist::None);

// Pure and seeded: the same (seed, corridorIndex, twist) always gives the same
// corridor, on the device and on the host. Corridor 0 is always one boulder
// then one walker (it teaches push-and-crush); corridor k has 2 + k hazards.
Corridor generate(uint32_t seed, uint8_t corridorIndex, Twist twist = Twist::None);

// The generator's own rules, as bits; 0 means the corridor is fair.
enum RuleViolation : uint8_t {
  kRuleStartClear = 1 << 0,   // something inside the first 80 px after the start
  kRuleExitClear = 1 << 1,    // something inside the last 40 px before the exit
  kRuleZone = 1 << 2,         // a hazard outside [kHazardMinX, kHazardMaxX]
  kRuleGap = 1 << 3,          // two hazards closer than kHazardGapPx, or out of order
  kRuleLavaWidth = 1 << 4,    // a lava too wide to cross, or outside its width range
  kRuleWalkerAggro = 1 << 5,  // a walker that would charge from the first frame
  kRuleCount = 1 << 6,        // wrong number of hazards for the index
};
uint8_t validate(const Corridor &corridor);

}  // namespace lab::barcrawl
