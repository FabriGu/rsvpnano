#pragma once

#include <cstdint>

// Every knob the tuning pass names (docs/lab/bar-crawl.md), in its order,
// then the rules they act on. Nothing here has run on hardware yet. Lane shapes
// live in BarCrawlLane.h, screen layout in BarCrawlView.cpp.
namespace lab::barcrawl {

// --- Step 2: sensitivity ------------------------------------------------------
constexpr float kTiltDeadG = 0.07f;                     // no motion below this
constexpr float kTiltFullG[3] = {0.48f, 0.38f, 0.28f};  // Low / Med / High
constexpr uint16_t kTiltTauMs = 70;                     // low-pass on the long-axis g
constexpr uint8_t kDefaultSensitivity = 1;              // Med; pref "bc_sens"
constexpr uint16_t kStartHoldMs = 500;  // right end down at full tilt this long starts a run

// --- Step 4: frame time -------------------------------------------------------
constexpr uint16_t kFrameMs = 33;         // lane and title ruler redraw period
constexpr uint16_t kAutoPauseGapMs = 250; // a longer gap (battery overlay, stall) pauses

// --- Step 6: idle -------------------------------------------------------------
constexpr float kIdleTiltDeltaG = 0.04f;        // about 2.3 degrees: less is "not moved"
constexpr uint32_t kIdleStillMs = 20000;        // tilt unchanged, no touch: put down
constexpr uint32_t kIdleNoProgressMs = 120000;  // no corridor cleared, no touch

// --- Step 7: feel -------------------------------------------------------------
constexpr uint16_t kCollapseStartMs = 2500;
constexpr float kCollapseBaseSpeedPxS = 24.0f;
constexpr float kCollapseSpeedPerCorridorPxS = 3.0f;
constexpr float kWalkerBaseSpeedPxS = 40.0f;
constexpr float kWalkerSpeedPerCorridorPxS = 8.0f;
constexpr float kWalkerMaxSpeedPxS = 90.0f;
constexpr uint16_t kLavaOffBaseMs = 1500;
constexpr uint16_t kLavaOffStepMs = 60;   // shorter per corridor
constexpr uint16_t kLavaOffMinMs = 1100;
constexpr uint16_t kLavaWarnMs = 400;
constexpr uint16_t kLavaOnBaseMs = 900;
constexpr uint16_t kLavaOnStepMs = 40;    // longer per corridor
constexpr int kPokeReachPx = 34;          // hero centre to walker centre
constexpr uint16_t kPokeMs = 120;         // how long the poke stays live
constexpr uint16_t kPokeCooldownMs = 250;

// --- Weekday twists (twistForDay): multiply the corridor's numbers ------------
constexpr float kTwistCollapseFactor = 1.4f;  // TUE
constexpr float kTwistSawFactor = 1.4f;       // THU: walker speed and its cap
constexpr float kTwistLavaOnFactor = 1.5f;    // SAT
constexpr int kLongRunCorridors = 7;          // SUN

// --- World (logical pixels along the 640 px bar; no scrolling) ---------------
constexpr int kWorldW = 640;
constexpr int kStartX = 56;        // hero centre at the start
constexpr int kExitX = 590;        // exit gate
constexpr int kHazardMinX = 140;   // hazards live in [kHazardMinX, kHazardMaxX]
constexpr int kHazardMaxX = 540;
constexpr int kStartClearPx = 80;  // nothing spawns this close after the start
constexpr int kExitClearPx = 40;   // nothing spawns this close before the exit
constexpr int kHazardGapPx = 44;   // free floor between two hazards
constexpr int kMaxEntities = 12;   // fixed array; no heap
constexpr int kCorridorsPerRun = 5;
constexpr int kMaxCorridors = 7;   // the longest run (kLongRunCorridors)
constexpr int kBaseHazards = 2;    // corridor k has kBaseHazards + k hazards
constexpr int kMaxGeneratedHazards = 6;
constexpr int kMaxLavaPerCorridor = 2;
constexpr int kMaxBouldersPerCorridor = 2;
constexpr int kMaxWalkersPerCorridor = 3;
static_assert(kLongRunCorridors <= kMaxCorridors, "runs fit the per-corridor marks");

// --- Hero, boulder, walker, lava ----------------------------------------------
constexpr int kHeroW = 10;
constexpr float kHeroMaxSpeedPxS = 300.0f;
constexpr int kBoulderW = 20;
constexpr float kBoulderSpeedFactor = 0.6f;  // rolls with the tilt; the hero rides its back
constexpr int kWalkerW = 10;
constexpr int kWalkerIdleWigglePx = 12;
constexpr float kWalkerIdleSpeedPxS = 30.0f;
constexpr int kAggroPx = 140;
// Spawn distance from the start: outside aggro even at the near end of the wiggle.
constexpr int kWalkerSafeSpawnPx = kAggroPx + kWalkerIdleWigglePx + 4;
constexpr int kLavaMinW = 28;
constexpr int kLavaMaxW = 56;
// Widest crossable lava while pushing a boulder:
// kBoulderSpeedFactor * kHeroMaxSpeedPxS * offMs / 1000 - kLavaCrossMarginPx.
constexpr int kLavaCrossMarginPx = 12;
constexpr uint16_t kKillMarkMs = 180;  // hollow box where a walker died

// --- Run rules and timing -------------------------------------------------------
constexpr uint16_t kDeathMs = 700;          // particle burst, then the corridor restarts
constexpr uint32_t kDeathPenaltyMs = 3000;  // added to the run clock per death
constexpr uint16_t kClearWipeMs = 500;      // wipe from the exit between corridors
constexpr uint16_t kSimStepMs = 10;
constexpr uint16_t kMaxFrameDtMs = 50;      // a slow frame is clamped to this
constexpr uint16_t kSampleStaleMs = 500;    // no IMU sample this long = sensor lost
constexpr uint32_t kParCapMs = 180000;      // the bot giving up: no par that day

// --- Ghost (best run of this session, RAM only) -----------------------------------
constexpr uint16_t kGhostSampleMs = 100;
constexpr int kGhostMaxSamples = 900;       // 90 s of play; 1.8 KB per track

}  // namespace lab::barcrawl
