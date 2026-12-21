#pragma once

#include <cstdint>

#include "lab/core/ShakeDetector.h"
#include "lab/rainstick/core/Impact.h"
#include "lab/rainstick/core/NoteRun.h"

// Every Rainstick knob a first flash may need to turn, in one place
// (docs/lab/rainstick.md, "Constants to tune"). Arduino-free. Geometry (grid,
// pegs, cell bits) stays in SandSim.h, the ring and the output ceiling in
// RainSynth.h: those are structure, not tuning.
namespace lab::rainstick {

// --- Gravity and rest (all in g along the bar) ------------------------------
constexpr float kGravityTauMs = 80.0f;  // low-pass on the tilt input
// Dead zone. Below this nothing is mobile, ever: it has to sit above the
// accelerometer's zero-g offset or sand creeps on a flat table. THE knob to
// raise if it does.
constexpr float kRestG = 0.12f;
constexpr float kFullG = 0.50f;            // with kThresholdSpread: where every grain is loose
constexpr float kThresholdSpread = 0.8f;   // thresholds span kRestG .. kRestG + 0.8 * (kFullG - kRestG)
constexpr float kRestHysteresisG = 0.03f;  // a loose grain rests again this far below its threshold
constexpr float kMaxInputG = 1.5f;         // input clamp (a shake reads far more than 1 g)

// A loose grain advances one cell per step with this probability: its speed.
constexpr float kMoveProbMin = 0.45f;
constexpr float kMoveProbMax = 1.0f;
constexpr float kMoveProbFullG = 0.8f;  // tilt at which kMoveProbMax is reached

// Lane drift: of 128 steps, how many times a rolling grain tries a diagonal
// before going straight. Pegs sit on every third row only, so without this a
// lone grain is bumped off its first peg into a peg-free row and glides the
// rest of the bar in silence. Raise it for more notes per grain.
constexpr uint32_t kLaneDriftPer128 = 8;

// Face erosion: the chance per step, at kFullG, that a resting grain with open
// space downhill is knocked loose whatever its own threshold (it then rolls
// until resting sand or the tube end stops it). Scales linearly down to zero
// at kRestG. Lower it for a sparser trickle; 0 turns it off.
constexpr float kErodeProbFullG = 0.0005f;

// --- Impacts ---------------------------------------------------------------
constexpr int kMinRunCells = 3;          // shortest run that makes a peg sound
constexpr int kPileRunCells = 8;         // shortest run that makes a landing sound
constexpr int kMaxImpactsPerStep = 24;   // the rest only feed the noise bed
constexpr int kImpactEnergyBase = 48;    // energy of the shortest audible run
constexpr int kImpactEnergyPerRunCell = 6;

// --- Interaction -----------------------------------------------------------
constexpr int kScatterCells = 36;   // longest throw of one shake (spec: 6, superseded)
constexpr int kDamRadiusCells = 16;  // finger dam: 32 px radius, a fingertip

// Shake = scatter + thunder. Framework defaults.
constexpr core::ShakeConfig kShake = {0.9f, 3, 40, 200, 600, 1200};

// --- Sound -----------------------------------------------------------------
constexpr float kVoiceMixGain = 0.7f;    // one voice into the soft clip: a gentle hit is about 0.12 FS
constexpr float kMinImpactAmp = 0.5f;    // amplitude of an energy-0 impact (energy 255 = 1.0)
constexpr float kPilePitchRatio = 0.5f;  // sand landing: an octave down...
constexpr float kPileGain = 0.6f;        // ...and softer
// The main loop delivers impacts in bursts (three steps after each screen
// flush). Each block plays half of what is waiting, spread evenly, so a burst
// becomes a patter instead of a 30 Hz flutter.
constexpr uint32_t kMaxTriggersPerBlock = 16;

// Noise bed (impacts beyond what the voices can play).
constexpr float kBedAttackMs = 10.0f;    // silence to kBedGainCap
constexpr float kBedReleaseMs = 180.0f;  // kBedGainCap to silence
constexpr float kBedGainCap = 0.15f;
constexpr float kBedFullOverflowPerBlock = 40.0f;  // overflow per block that reaches the cap
constexpr float kBedHighPassHz = 2500.0f;
constexpr float kBedMakeupGain = 2.0f;   // brings the band-passed noise back to about unit peak

// Thunder (a shake).
constexpr float kThunderMs = 350.0f;
constexpr float kThunderHz = 500.0f;
constexpr float kThunderBandwidthHz = 150.0f;
constexpr float kThunderAttackMs = 15.0f;
constexpr float kThunderGain = 0.9f;  // RMS into the soft clip at the top of the burst

// --- Sand timer (core/SandTimer.h) ------------------------------------------
// Tipped at least this far (about 27 degrees: every grain is loose there) the
// timer runs; flatter, it pauses.
constexpr float kTimerTipG = 0.45f;
constexpr int kTimerMaxMeters = 4;  // grains let through per update, catch-up included
constexpr int kTimerSettings = 4;   // Off, 5M, 10M, 25M (pref rs_timer 0..3)
constexpr uint32_t kTimerDurationsMs[kTimerSettings] = {0, 300000, 600000, 1500000};

// --- Mode timings (RainstickMode.cpp) ---------------------------------------
constexpr uint32_t kFrameIntervalMs = 33;      // at most 30 frames per second
constexpr uint32_t kKeepAwakeMs = 60000;       // awake this long after touch or a real tilt change
constexpr float kKeepAwakeTiltDeltaG = 0.05f;  // "real": more than any sensor offset drift
constexpr uint32_t kDamArmMs = 150;            // a touch held this still this long becomes the dam
constexpr int kDamStillPx = 12;                // ...within this much movement (a swipe never does)
constexpr uint32_t kImuStaleMs = 500;          // no new sample for this long: the IMU stopped answering
constexpr uint32_t kHintMs = 3000;             // the entry hint, unless sand moves first
constexpr uint32_t kDoneNoteMs = 60000;        // "TIME UP" stays this long, or until the next run
constexpr uint8_t kPluckEnergy = 160;          // a tap plucks the peg under the finger

// --- Mode sounds (played through the synth, in the current material) --------
constexpr NoteRun kDoneRun = {20, 40, 8, 16, 255, 90};    // TIME UP: 8 ascending notes, twice
constexpr NoteRun kPreviewRun = {40, 80, 4, 4, 200, 70};  // a new material: four notes
constexpr Impact kMenuTick = {160, 64, ImpactKind::Peg};  // options list: one row moved
constexpr Impact kTimerTick = {160, 200, ImpactKind::Peg};  // options list: timer changed

}  // namespace lab::rainstick
