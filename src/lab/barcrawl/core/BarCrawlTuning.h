#pragma once

#include <cstdint>

#include "lab/core/ShakeDetector.h"

// Every Bar Crawl number in one place. Nothing here has run on hardware yet:
// docs/lab/bar-crawl.md lists the one on-device tuning pass and which of these
// to change for each symptom.
namespace lab::barcrawl {

// --- World (logical pixels along the 640 px bar; no scrolling) ---------------
constexpr int kWorldW = 640;
constexpr int kStartX = 56;        // hero centre at the start, inset from the left thumb
constexpr int kExitX = 590;        // exit gate, inset from the right thumb
constexpr int kHazardMinX = 140;   // hazards live in [kHazardMinX, kHazardMaxX]
constexpr int kHazardMaxX = 540;
constexpr int kStartClearPx = 80;  // nothing spawns this close after the start
constexpr int kExitClearPx = 40;   // nothing spawns this close before the exit
constexpr int kHazardGapPx = 44;   // free floor between two hazards
constexpr int kMaxEntities = 12;   // fixed array; no heap
constexpr int kCorridorsPerRun = 5;
constexpr int kBaseHazards = 2;       // corridor k has kBaseHazards + k hazards
constexpr int kMaxGeneratedHazards = 6;  // what still fits the hazard zone with the gaps
constexpr int kMaxLavaPerCorridor = 2;
constexpr int kMaxBouldersPerCorridor = 2;
constexpr int kMaxWalkersPerCorridor = 3;

// --- Hero and the tilt curve --------------------------------------------------
constexpr int kHeroW = 10;
constexpr float kHeroMaxSpeedPxS = 300.0f;
constexpr uint16_t kTiltTauMs = 70;       // low-pass on the long-axis g
constexpr float kTiltDeadG = 0.07f;       // no motion below this
constexpr float kTiltFullG[3] = {0.48f, 0.38f, 0.28f};  // Low / Med / High sensitivity
constexpr uint8_t kDefaultSensitivity = 1;               // Med; pref "bc_sens"

// --- Boulder --------------------------------------------------------------------
constexpr int kBoulderW = 20;
constexpr float kBoulderSpeedFactor = 0.6f;  // rolls with the same tilt, slower than the hero
// Speed of hero + boulder while he leans on it. Below kBoulderSpeedFactor it
// has no effect: the boulder simply rolls away from him.
constexpr float kPushSpeedFactor = 0.6f;

// --- Walker ---------------------------------------------------------------------
constexpr int kWalkerW = 10;
constexpr int kWalkerIdleWigglePx = 12;
constexpr float kWalkerIdleSpeedPxS = 30.0f;
constexpr int kAggroPx = 140;
constexpr float kWalkerBaseSpeedPxS = 40.0f;
constexpr float kWalkerSpeedPerCorridorPxS = 8.0f;
constexpr float kWalkerMaxSpeedPxS = 90.0f;
// A walker spawns at least this far (centre to hero centre) from the start, so
// even at the near end of its idle wiggle it is outside aggro range.
constexpr int kWalkerSafeSpawnPx = kAggroPx + kWalkerIdleWigglePx + 4;

// --- Lava -----------------------------------------------------------------------
constexpr int kLavaMinW = 28;
constexpr int kLavaMaxW = 56;
constexpr uint16_t kLavaOffBaseMs = 1500;
constexpr uint16_t kLavaOffStepMs = 60;   // shorter per corridor
constexpr uint16_t kLavaOffMinMs = 1100;
constexpr uint16_t kLavaWarnMs = 400;
constexpr uint16_t kLavaOnBaseMs = 900;
constexpr uint16_t kLavaOnStepMs = 40;    // longer per corridor
// Widest lava that can be crossed inside one off phase while pushing a boulder:
// kPushSpeedFactor * kHeroMaxSpeedPxS * offMs / 1000 - kLavaCrossMarginPx.
constexpr int kLavaCrossMarginPx = 12;

// --- Collapse (what makes waiting lose) -----------------------------------------
constexpr uint16_t kCollapseStartMs = 2500;
constexpr float kCollapseBaseSpeedPxS = 24.0f;
constexpr float kCollapseSpeedPerCorridorPxS = 3.0f;

// --- Poke (tap) and quake (shake) -----------------------------------------------
constexpr int kPokeReachPx = 34;          // hero centre to walker centre
constexpr uint16_t kPokeMs = 120;         // how long the poke stays live
constexpr uint16_t kPokeCooldownMs = 250;
constexpr uint16_t kQuakeRechargeMs = 7000;
constexpr uint16_t kQuakeStunMs = 2000;
constexpr int kQuakeKillPx = 90;
constexpr uint16_t kQuakeFlashMs = 150;   // whole-lane flash, the quake's visual twin
constexpr uint16_t kKillMarkMs = 180;     // hollow box where a walker died

// --- Shake handling (red-team fixes) ----------------------------------------------
// {peakG, crossings, minGapMs, maxGapMs, windowMs, refractoryMs, gravityTauMs, suspectG}
// One tilt reversal makes at most two alternating crossings, so three are
// needed: steering cannot fire a quake. The detector is fed without the long
// axis (feedQuakeDetector in BarCrawlInput.h), so steering cannot trip
// suspectG either; with that axis in, every brisk tilt froze the hero.
constexpr core::ShakeConfig kQuakeShake{0.6f, 3, 40, 200, 500, 800, 300, 0.3f};
constexpr uint16_t kSuspectFreezeMs = 200;  // longest the hero is held while a shake may be starting
constexpr int kHistoryEntries = 32;         // hero position history, one entry per sim step
constexpr uint16_t kRewindMs = 150;         // confirmed quake: hero goes back this far

// --- Run rules --------------------------------------------------------------------
constexpr uint16_t kDeathMs = 700;          // particle burst before the corridor restarts
constexpr uint32_t kDeathPenaltyMs = 3000;  // added to the run clock per death
constexpr uint16_t kClearWipeMs = 500;      // wipe from the exit between corridors

// --- Timing -----------------------------------------------------------------------
constexpr uint16_t kSimStepMs = 10;
constexpr uint16_t kMaxFrameDtMs = 50;      // a slow frame is clamped to this
constexpr uint16_t kAutoPauseGapMs = 250;   // a longer gap (battery overlay, stall) pauses
constexpr uint16_t kFrameMs = 33;           // lane redraw period
constexpr uint16_t kFooterMinRedrawMs = 250;  // footer band: at most 4 times a second
constexpr uint16_t kTitleRedrawMs = 66;     // title ruler dot
constexpr uint32_t kKeepAwakeAfterInputMs = 30000;
constexpr uint16_t kSampleStaleMs = 500;    // no IMU sample for this long = sensor lost
constexpr uint16_t kResultTapGuardMs = 600; // a late poke tap must not restart the run
constexpr uint16_t kPenaltyFlashMs = 1500;  // "+3" in the HUD after a death
constexpr uint16_t kFooterNoteMs = 1200;    // "QUAKE NOT CHARGED"

// --- Touch ------------------------------------------------------------------------
// The panel reports one contact, and Input only reports a tap once the glass is
// empty. A contact that stays down longer than this is a resting finger: it
// can no longer poke, and the screens say taps are blocked until it lifts.
// Above Input's own 300 ms tap limit, so a slow tap still pokes.
constexpr uint16_t kTouchRestMs = 600;
// No touch event for this long while a contact is open: the touch controller
// dropped out without a release (Input gives up after 5 x 250 ms), so the
// contact is forgotten instead of blocking taps for ever.
constexpr uint16_t kTouchEventStaleMs = 1500;

// --- Unattended run (a run keeps the device awake, so it must not last for ever) ---
constexpr float kIdleTiltDeltaG = 0.04f;        // about 2.3 degrees: less than this is "not moved"
constexpr uint32_t kIdleStillMs = 20000;        // tilt unchanged and no touch: the bar was put down
constexpr uint32_t kIdleNoProgressMs = 120000;  // no corridor cleared and no touch: nobody is playing

// --- Ghost (best run of this session, RAM only) -----------------------------------
constexpr uint16_t kGhostSampleMs = 100;
constexpr int kGhostMaxSamples = 900;       // 90 s of play; 1.8 KB per track

// --- Screen layout (rows of the 172 px tall bar) -----------------------------------
constexpr int kHudTop = 4;
constexpr int kHudBottom = 22;
constexpr int kLaneTop = 40;
constexpr int kLaneBottom = 132;            // 92 rows
constexpr int kLaneH = kLaneBottom - kLaneTop;
constexpr int kFooterTop = 144;
constexpr int kFooterBottom = 164;

// --- Lane shapes (identity is coded by shape and height, never hue alone) ----------
constexpr int kHeroNotchRow = 24;           // 2 px notch on the hero's leading side
constexpr int kHeroNotchH = 2;
constexpr int kHeroNotchFromCol = 4;
constexpr int kWalkerHeightPct = 50;        // tallest saw tooth
constexpr int kWalkerToothCols = 5;
constexpr int kWalkerToothStepPx = 4;
constexpr int kLavaOffHeightPct = 20;       // dim embers
constexpr int kLavaWarnHeightPct = 60;      // flickering
constexpr int kLavaLiveHeightPct = 100;
constexpr int kLavaFlickerPx = 8;
constexpr uint16_t kLavaFlickerMs = 66;
constexpr int kBoulderHeightPct = 44;       // block centred on the lane's middle
constexpr int kGateW = 6;
constexpr int kGateDashPx = 6;
constexpr uint16_t kGateBlinkMs = 300;
constexpr int kGhostOutlinePx = 2;
constexpr int kPokeBracketH = 32;
constexpr int kPokeBracketArmPx = 6;
constexpr int kFloorPx = 2;
constexpr int kParticleCount = 12;

// --- Sound cues (each has a visual twin; the game is complete without a speaker) ---
constexpr uint16_t kPokeHz = 1800;
constexpr uint16_t kPokeNoteMs = 30;
constexpr uint16_t kKillHz1 = 900;
constexpr uint16_t kKillHz2 = 1400;
constexpr uint16_t kKillNoteMs = 45;
constexpr uint16_t kQuakeNoiseHz = 400;     // noise wave; the pitch only has to be non-zero
constexpr uint16_t kQuakeNoiseMs = 200;
constexpr uint16_t kDeathHz = 300;
constexpr uint16_t kDeathNoteMs = 150;
constexpr uint16_t kClearHz[3] = {523, 659, 784};  // C-E-G
constexpr uint16_t kClearNoteMs = 70;

}  // namespace lab::barcrawl
