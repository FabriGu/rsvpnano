#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <vector>

#include "lab/lightbrush/LightBrushSettings.h"
#include "lab/lightbrush/core/SweepTracker.h"

// The words on the Light Brush setup screen: row labels, the status row and
// the notices it can show.
namespace lab::lightbrush {

enum MainRow : size_t { RowPaint, RowText, RowSource, RowPace, RowAdvanced, RowBack, RowStatus };
enum AdvancedRow : size_t { AdvSlit, AdvSweep, AdvColour, AdvMirror, AdvFlip, AdvGrip, AdvBack };

// Row 0 shares its line with the battery badge DisplayManager::renderMenu
// draws at the right edge, which starts as far left as x = 570 ("4.05V"). Menu
// text starts at x = 28 and advances 12 px a character, so this many
// characters end at x = 554 and leave a gap.
constexpr size_t kPaintRowMaxChars = 44;
// Only the latched direction paints, so the text reads the right way round
// for one sweep direction; Mirror is for the other.
constexpr char kPaintRowLeftToRight[] = "PAINT - sweep left to right (camera view)";
constexpr char kPaintRowRightToLeft[] = "PAINT - sweep right to left (camera view)";
static_assert(sizeof(kPaintRowLeftToRight) - 1 <= kPaintRowMaxChars, "PAINT row would run under the battery badge");
static_assert(sizeof(kPaintRowRightToLeft) - 1 <= kPaintRowMaxChars, "PAINT row would run under the battery badge");

constexpr const char *kHintDefault = "CAMERA 2-4 S EXPOSURE - SCREEN FACES LENS";
constexpr const char *kNoticeHoldStill = "HOLD STILL - COULD NOT ZERO THE GYRO";
constexpr const char *kNoticeNoGyro = "GYRO UNAVAILABLE - TIMED ONLY";
constexpr const char *kNoticeImuStopped = "MOTION SENSOR STOPPED - TRY AGAIN";
constexpr const char *kNoticeNoSweep = "NO SWEEP FOR 15 S - BACK TO SETUP";
constexpr const char *kNoticeNotRested = "NOT HELD STILL FOR 15 S - BACK TO SETUP";
constexpr const char *kNoticeNoText = "NO TEXT - SET THE TEXT FIRST";
constexpr const char *kNoticeNoBookLine = "NO BOOK LINE - OPEN A BOOK FIRST";
constexpr const char *kNoticeTextEmpty = "EMPTY TEXT - KEPT THE OLD ONE";
constexpr const char *kNoticeNotSaved = "SETTING NOT SAVED - STORAGE ERROR";
constexpr const char *kNoticeNoKeyboard = "KEYBOARD COULD NOT OPEN";

// Everything the main page shows besides the settings themselves.
struct SetupView {
  PacePlan plan;          // the pace that will really be used, and why
  bool gyroOk = false;
  bool soundFailed = false;
  String bookPreview;     // what BOOK LINE would paint; empty when there is none
  String status;          // the last row
};

// The last row: a notice if there is one, else the last pass
// ("LAST SWEEP 2.1 S  58 DEG  71/71 COLS", plus " - SLOWER" or " - WIDER" when
// the pass says so), else the camera hint.
String statusLine(const String &notice, bool hasStats, const SweepStats &stats);

std::vector<String> mainRows(const Settings &settings, const SetupView &view);
std::vector<String> advancedRows(const Settings &settings);

// Flips the setting behind an Advanced row and stores it. False when it could
// not be stored (the change still applies until power off). AdvBack is not a
// setting: nothing changes and the result is true.
bool toggleAdvanced(Settings &settings, Preferences &prefs, size_t row);

}  // namespace lab::lightbrush
