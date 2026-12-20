#pragma once

#include <cstdint>

// Every Light Brush calibration value in one place. None of these has been
// tuned on hardware yet; docs/lab/light-brush.md says which ones the first
// camera session is expected to change.
namespace lab::lightbrush {

// --- Image strip -----------------------------------------------------------
constexpr int kStripRows = 7;          // the tiny font is 5 x 7
constexpr int kGlyphWidth = 5;
constexpr int kGlyphGap = 1;
constexpr int kMaxTextChars = 24;      // longer text is clamped
constexpr int kMaxGyroChars = 12;      // longer text is forced to TIMED 6 S
constexpr int kPatternColumns = 120;   // RAINBOW and COMET
constexpr int kTestCardColumns = 61;   // ticks on 0, 10, ... 60
constexpr int kTestCardTickEvery = 10;
constexpr int kTestCardStartColumns = 3;  // solid block that marks the first columns
constexpr int kCometHeadColumns = 6;
// 6 * 24 - 1 = 143 columns for the longest text.
constexpr int kMaxStripColumns = 144;

// --- Geometry (logical landscape pixels) -----------------------------------
constexpr int kWandLengthPx = 640;     // logical x: the long side, held vertical
constexpr int kSlitCenterY = 86;
constexpr int kSlitThinPx = 16;        // default
constexpr int kSlitMidPx = 48;
constexpr int kGripInsetPx = 120;      // kept black at the hand end
// The bar counts as "upright" when gravity along its long side is at least
// this; below it the last known top end is kept.
constexpr float kUprightMinG = 0.5f;

// --- Gyro bias and gravity (captured during the countdown) -----------------
constexpr uint32_t kBiasWindowMs = 600;
// "Still" means still enough for the MEAN of the window to be the bias, not
// motionless: hand tremor is zero-mean and averages out. Two per-axis limits:
// - spread (max - min over the window) catches a bar that is being moved. It
//   has to clear what a free hand does. ESTIMATE, not measured: the gyro's own
//   noise at this range and rate is about 0.8 dps peak to peak and tremor adds
//   a few dps, so the 1.5 dps this started at would mostly have refused a
//   hand-held bar. Lab > Motion check shows the live rate for tuning.
// - drift (mean of the older half against the newer half) catches a bar that
//   is still settling or being turned slowly, which tremor never looks like.
//   It is also the size of the bias error that can get through: 1 dps is
//   about 3 degrees over a 3 s sweep.
constexpr float kBiasMaxSpreadDps = 6.0f;
constexpr float kBiasMaxDriftDps = 1.0f;
constexpr uint32_t kBiasRetryMs = 3000;     // extra wait after the countdown
constexpr float kGravityTauMs = 150.0f;
constexpr float kGravityMinG = 0.8f;        // outside this the latch is refused
constexpr float kGravityMaxG = 1.2f;
constexpr uint32_t kMaxSampleGapMs = 50;    // a longer gap is never integrated

// --- Sweep tracking --------------------------------------------------------
constexpr float kDirLatchDeg = 3.0f;
constexpr float kLatencyMs = 30.0f;         // IMU read to light on the panel
constexpr float kMinPaintRateDps = 6.0f;    // slower than this: slit drawn black
constexpr float kStartRateDps = 20.0f;
constexpr uint32_t kStartHoldMs = 50;
// The pass ends when the bar has turned less than kStallRateDps * kStallMs
// (3 degrees) in kStallMs, i.e. its rate stayed under kStallRateDps. Measured
// as an angle so hand tremor, which averages to nothing, cannot hold it open.
constexpr float kStallRateDps = 5.0f;
constexpr uint32_t kStallMs = 600;
constexpr float kStallMoveDeg = kStallRateDps * static_cast<float>(kStallMs) / 1000.0f;
// The lead follows the measured rate, so tremor makes the angle wobble a
// little. A dip of up to this much below the furthest angle reached is treated
// as wobble (the column holds); more than that is the bar really going back.
constexpr float kBacktrackToleranceDeg = 0.5f;
constexpr float kStallMinProgress = 0.30f;  // a stall before this is a false start
constexpr float kSweepDegDefault = 70.0f;
constexpr float kSweepDegWide = 90.0f;
constexpr float kSweepDegMax = 90.0f;       // arc correction is only sane up to here
constexpr float kSweepDegMin = 20.0f;
constexpr uint32_t kMaxColumnsPerSec = 60;
constexpr uint32_t kMinColumnPeriodUs = 1000000u / kMaxColumnsPerSec;
// READY with no sweep (one deadline per READY: a false start does not extend
// it), and the longest wait for stillness before a repeat take.
constexpr uint32_t kArmTimeoutMs = 15000;
constexpr uint32_t kMaxPaintMs = 20000;     // a started pass never runs longer
// Before a repeat take: gyro pace needs this long a still window (the bias is
// taken from it); timed pace, which needs no bias, simply waits this long.
constexpr uint32_t kRearmStillMs = 1000;

// --- Timed pace ------------------------------------------------------------
constexpr uint32_t kTimedShortMs = 3000;
constexpr uint32_t kTimedLongMs = 6000;
// Timed passes repeat without a touch; this many in a row and the mode goes
// back to its setup screen so a forgotten bar does not paint all night.
constexpr uint8_t kTimedMaxPasses = 10;

// --- Cues ------------------------------------------------------------------
constexpr uint8_t kCountdownBeeps = 3;
constexpr uint32_t kCountdownIntervalMs = 1000;
constexpr uint16_t kCountdownHz = 880;
constexpr uint16_t kCountdownNoteMs = 80;
constexpr uint32_t kCountdownFlashMs = 80;
constexpr uint16_t kReadyHz = 1320;
constexpr uint16_t kReadyNoteMs = 300;
constexpr uint16_t kDoneHz = 660;
constexpr uint16_t kDoneNoteMs = 120;
constexpr uint16_t kDoneGapMs = 80;
// "It failed, look at the screen": a square-wave buzz (a small speaker barely
// plays a 220 Hz sine; the harmonics carry it), unlike every other cue.
constexpr uint16_t kErrorHz = 220;
constexpr uint16_t kErrorNoteMs = 400;
constexpr float kErrorAmp = 0.6f;
// The sequencer is idle once the last sample is rendered, but up to 4 x 240
// frames (60 ms at 16 kHz) are still in the I2S queue, and stopping the audio
// engine zeroes that queue. Wait this long after idle before stopping.
constexpr uint32_t kCueTailMs = 100;

// --- Fault handling --------------------------------------------------------
// Gyro pace with no new IMU sample for this long: abort to setup and say so.
constexpr uint32_t kSampleStaleMs = 500;
// update() not called for this long while armed (a notice was on screen): the
// countdown starts over instead of trusting timers that ran without it.
constexpr uint32_t kLoopStallMs = 250;
// Showing fewer than this share of the columns the sweep went over means it
// was too fast for the display; going over fewer than this share of all the
// columns means it stopped short of the set angle.
constexpr float kGoodCoverage = 0.9f;

// --- Colours (RGB565) ------------------------------------------------------
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}
constexpr uint16_t kBlack = 0x0000;
constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kCountdownFlashColor = rgb565(64, 0, 0);  // dim red
constexpr uint16_t kTestCardTop = rgb565(255, 0, 0);
constexpr uint16_t kTestCardStart = rgb565(255, 255, 0);
constexpr uint16_t kTestCardMid = rgb565(0, 96, 255);
constexpr uint16_t kTestCardBase = rgb565(0, 255, 0);

}  // namespace lab::lightbrush
