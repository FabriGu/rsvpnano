#pragma once

#include <cstddef>
#include <cstdint>

// Every Light Brush calibration value in one place. None of these has been
// tuned on hardware yet. The first section is the table in
// docs/lab/light-brush.md ("Tuning"): the values the first camera session is
// expected to change. The rest are design limits.
namespace lab::lightbrush {

// ===========================================================================
// TUNE ON HARDWARE (docs/lab/light-brush.md, Tuning)
// ===========================================================================

// IMU read to light on the panel. The lead added to the angle is
// rate x latency. Picked on the device from Options > Latency; the default is
// kLatencyStepsMs[kLatencyDefaultIndex].
constexpr uint16_t kLatencyStepsMs[] = {0, 15, 30, 45, 60};
constexpr size_t kLatencyStepCount = sizeof(kLatencyStepsMs) / sizeof(kLatencyStepsMs[0]);
constexpr uint8_t kLatencyDefaultIndex = 2;

// Degrees of swing per strip column. 1 degree gives square cells at about
// 0.57 m from the pivot (the 86 mm bar carries 7 rows of about 10 mm, and 1
// degree at 0.57 m is 10 mm). Options > Width: Wide uses kWidePitchDeg.
constexpr float kColumnPitchDeg = 1.0f;
constexpr float kWidePitchDeg = 1.5f;

// ESTIMATE: the sign of the yaw rate that means a sweep from the camera's
// left to its right. Checked by the Test Card: its yellow block must be at the
// left of the photo whichever way the bar was swept.
constexpr int kCameraYawSign = +1;

// The backlight while armed but not lighting the slit (waiting for a sweep,
// rearming, the done tail): an LCD's black still glows. 100 disables it.
constexpr uint8_t kDarkBacklightPercent = 1;

// Dark pixels at the end of each of the 7 row cells along the bar: the
// deliberate dot-matrix look in the photo.
constexpr int kRowGapPx = 6;

// Stillness for the gyro bias (captured at the end of the countdown and
// before each repeat take). "Still" means still enough for the MEAN of the
// window to be the bias, not motionless: tremor is zero-mean.
// - spread (max - min per axis over the window) catches a bar being moved.
//   ESTIMATE: sensor noise is about 0.8 dps peak to peak and a free hand adds
//   a few dps. Lab > Motion check shows the live rate.
// - drift (mean of the older half against the newer half) catches a bar
//   still settling. It is also the bias error that can get through: 1 dps is
//   about 3 degrees over a 3 s sweep.
constexpr float kBiasMaxSpreadDps = 6.0f;
constexpr float kBiasMaxDriftDps = 1.0f;

// What counts as the start of a sweep: this rate held this long. The
// direction of the pass is the direction of that start.
constexpr float kStartRateDps = 20.0f;
constexpr uint32_t kStartHoldMs = 50;
constexpr float kMinPaintRateDps = 6.0f;  // slower than this: slit drawn black

// The pass ends when the bar has turned less than kStallRateDps * kStallMs
// (3 degrees) in kStallMs. Measured as an angle so tremor cannot hold it open.
constexpr float kStallRateDps = 5.0f;
constexpr uint32_t kStallMs = 600;
constexpr float kStallMinProgress = 0.30f;  // a stall before this is a false start

// Slit width across the short side.
constexpr int kSlitThinPx = 16;
constexpr int kSlitMidPx = 48;

// The bar counts as upright when gravity along its long side is at least
// this; below it the last known top end is kept.
constexpr float kUprightMinG = 0.5f;

// ===========================================================================
// Design limits
// ===========================================================================

// --- Image strip -----------------------------------------------------------
constexpr int kStripRows = 7;        // the tiny font is 5 x 7
constexpr int kMaxTextChars = 15;    // textColumns(15) = 89: one sweep holds no more
constexpr int kMaxStripColumns = 120;

// --- Geometry (logical landscape pixels) -----------------------------------
constexpr int kWandLengthPx = 640;   // logical x: the long side, held vertical
constexpr int kSlitCenterY = 86;
constexpr int kGripInsetPx = 120;    // always kept black at the hand end

// --- Gyro bias and gravity -------------------------------------------------
constexpr uint32_t kBiasWindowMs = 600;
constexpr uint32_t kBiasRetryMs = 3000;     // extra wait after the countdown
constexpr float kGravityTauMs = 150.0f;
constexpr float kGravityMinG = 0.8f;        // outside this the latch is refused
constexpr float kGravityMaxG = 1.2f;
constexpr uint32_t kMaxSampleGapMs = 50;    // a longer gap is never integrated

// --- Sweep tracking --------------------------------------------------------
constexpr float kStallMoveDeg = kStallRateDps * static_cast<float>(kStallMs) / 1000.0f;
// The lead follows the measured rate, so tremor makes the angle wobble. A dip
// of up to this below the furthest angle reached holds the column; more is
// the bar really going back.
constexpr float kBacktrackToleranceDeg = 0.5f;
constexpr float kSweepDegMin = 20.0f;
constexpr float kSweepDegMax = 90.0f;       // arc correction is only sane up to here
constexpr uint32_t kMaxColumnsPerSec = 60;
constexpr uint32_t kMinColumnPeriodUs = 1000000u / kMaxColumnsPerSec;
// READY with no sweep (one deadline per READY: a false start does not extend
// it), and the longest wait for stillness before a repeat take.
constexpr uint32_t kArmTimeoutMs = 15000;
constexpr uint32_t kMaxPaintMs = 20000;     // a started pass never runs longer
// Before a repeat take: gyro pace needs this long a still window; timed pace
// simply waits this long.
constexpr uint32_t kRearmStillMs = 1000;

// --- Timed pace ------------------------------------------------------------
constexpr uint32_t kTimedMs = 3000;
// After Go the slit stays black this long before column 0, so the sweep is
// under way when the picture starts.
constexpr uint32_t kTimedLeadInMs = 500;
// The lead-in is dark at kDarkBacklightPercent too; the backlight comes up this
// long before column 0, the same head start a gyro sweep gets from its start
// hold.
constexpr uint32_t kTimedBacklightLeadMs = kStartHoldMs;
static_assert(kTimedBacklightLeadMs < kTimedLeadInMs, "the lead-in must start dark");
// Timed passes repeat without a touch; this many in a row and the mode goes
// back to setup so a forgotten bar does not paint all night.
constexpr uint8_t kTimedMaxPasses = 10;

// --- Countdown -------------------------------------------------------------
constexpr uint8_t kCountdownBeats = 3;
constexpr uint32_t kCountdownIntervalMs = 1000;
constexpr uint32_t kCountdownMs = kCountdownBeats * kCountdownIntervalMs;
constexpr uint32_t kCountdownFlashMs = 80;
constexpr float kCountdownFlashLevel = 0.25f;  // of the theme accent

// --- Fault handling --------------------------------------------------------
// Gyro pace with no new IMU sample for this long: abort to setup and say so.
constexpr uint32_t kSampleStaleMs = 500;
// update() not called for this long while armed (a notice was on screen): the
// countdown starts over instead of trusting timers that ran without it.
constexpr uint32_t kLoopStallMs = 250;
// Showing fewer than this share of the columns the sweep went over means it
// was too fast for the display; going over fewer than this share of all the
// columns means it stopped short.
constexpr float kGoodCoverage = 0.9f;

}  // namespace lab::lightbrush
