#pragma once

#include <cstddef>

#include "lab/core/TinyText.h"
#include "lab/lightbrush/core/PaintPlan.h"

// The setup screen's result line: how the last take went, in words the tiny
// font can draw. Arduino-free, so the host tests check every line fits.
namespace lab::lightbrush {

constexpr size_t kResultMaxChars = core::kTinyTextMaxChars;

constexpr char kResultHint[] = "CAMERA 2-4 S EXPOSURE - SCREEN FACES LENS";
constexpr char kProblemHoldStill[] = "HOLD STILL - GYRO NOT ZEROED";
constexpr char kProblemImuStopped[] = "MOTION SENSOR STOPPED - TRY AGAIN";
constexpr char kProblemNoSweep[] = "NO SWEEP - BACK TO SETUP";
constexpr char kProblemNotRested[] = "NOT HELD STILL - BACK TO SETUP";
static_assert(core::tinyTextOk(kResultHint), "tiny font");
static_assert(core::tinyTextOk(kProblemHoldStill), "tiny font");
static_assert(core::tinyTextOk(kProblemImuStopped), "tiny font");
static_assert(core::tinyTextOk(kProblemNoSweep), "tiny font");
static_assert(core::tinyTextOk(kProblemNotRested), "tiny font");

// The first word of a take's line ("GOOD", "TOO FAST", ...).
const char *verdictWord(Verdict verdict);

// "GOOD  2.1 S  58 DEG  71/71 COLS  TAKE 3" (gyro), "TIMED  3.0 S  71/71 COLS
// TAKE 3" (timed), or kProblemNoSweep. Fields that would take the line past
// kResultMaxChars are left out, the verdict never. Returns the length.
size_t formatResult(Verdict verdict, const SweepStats &stats, int take, char *out, size_t size);

}  // namespace lab::lightbrush
