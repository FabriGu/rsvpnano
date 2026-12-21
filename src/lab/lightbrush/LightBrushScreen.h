#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <vector>

#include "display/DisplayManager.h"
#include "input/Input.h"
#include "lab/core/TouchGesture.h"
#include "lab/core/TinyText.h"
#include "lab/lightbrush/LightBrushSettings.h"
#include "lab/lightbrush/core/PaintPlan.h"
#include "lab/lightbrush/core/TextStrip.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

// The two Light Brush screens that are not armed: SETUP (a canvas: header, a
// live preview of the strip, what the take will be, how the last one went)
// and OPTIONS (a lab::ListMenu). These functions draw only; the mode flushes.
namespace lab::lightbrush {

// Options rows, in order. Real rows first, Back last.
enum OptionRow : size_t {
  OptText,
  OptPace,
  OptColor,
  OptWidth,
  OptSlit,
  OptLatency,
  OptMirror,
  OptFlip,
  OptBack,
};

// Compile-time checks that a note keeps the canonical words of LabText.h.
constexpr bool startsWith(const char *text, const char *prefix) {
  for (; *prefix != '\0'; ++text, ++prefix) {
    if (*text != *prefix) {
      return false;
    }
  }
  return true;
}
constexpr size_t textLength(const char *text) {
  size_t length = 0;
  while (text[length] != '\0') {
    ++length;
  }
  return length;
}
constexpr bool endsWith(const char *text, const char *suffix) {
  return textLength(text) >= textLength(suffix) && startsWith(text + textLength(text) - textLength(suffix), suffix);
}

// Footer notes on the setup screen.
constexpr char kNoteNotSaved[] = "NOT SAVED - STORAGE ERROR";
constexpr char kNoteKeyboardFailed[] = "KEYBOARD FAILED";
constexpr char kNoteEmptyText[] = "EMPTY TEXT - KEPT THE OLD ONE";
static_assert(endsWith(kNoteNotSaved, ui::kStorageError), "canonical text");
// Degraded states, at header right (rotating every kDegradedRotateMs): the
// canonical text, then the consequence.
constexpr char kNoteNoGyro[] = "NO GYRO - TIMED ONLY";
constexpr char kNoteNoSpeaker[] = "NO SPEAKER - SEE FLASHES";
static_assert(startsWith(kNoteNoSpeaker, ui::kNoSpeaker), "canonical text");
constexpr uint32_t kDegradedRotateMs = 4000;
// ui::header fits its right text into kScreenW / 2 - kMarginX (308 px), else
// cuts it with "...". Tiny glyphs are 5 px plus a 1 px gap, times the scale,
// less the last gap: 25 characters at kScaleBody.
constexpr size_t kHeaderNoteMaxChars =
    static_cast<size_t>((ui::kScreenW / 2 - ui::kMarginX + ui::kScaleBody) / (6 * ui::kScaleBody));
static_assert(kHeaderNoteMaxChars == 25, "header right width");
static_assert(core::tinyTextOk(kNoteNotSaved), "tiny font");
static_assert(core::tinyTextOk(kNoteKeyboardFailed), "tiny font");
static_assert(core::tinyTextOk(kNoteEmptyText), "tiny font");
static_assert(core::tinyTextOk(kNoteNoGyro, kHeaderNoteMaxChars), "tiny font, fits the header");
static_assert(core::tinyTextOk(kNoteNoSpeaker, kHeaderNoteMaxChars), "tiny font, fits the header");

// Everything the setup screen shows.
struct SetupView {
  const Settings *settings = nullptr;
  const Strip *strip = nullptr;   // exactly what a take will paint
  bool gyroOk = false;            // the pace shown follows from this and settings
  bool soundOk = false;
  // The result line: a problem, else the last take, else the camera hint.
  const char *problem = nullptr;
  bool hasTake = false;
  Verdict verdict = Verdict::Good;
  SweepStats stats;
  int take = 0;
  // A footer note in place of the hint while it lasts (nullptr: none).
  const char *note = nullptr;
  bool noteProblem = false;
  uint32_t noteUntilMs = 0;
  uint32_t headerSlot = 0;  // which degraded note the header shows
};

// Shows a footer note for kNoteMs, or kProblemNoteMs when it is a problem.
void setNote(SetupView &view, const char *note, bool problem, uint32_t nowMs);

// Time-driven redraws on the setup screen: an expired note goes, and with two
// degraded notes the header rotates. Returns the bands to flush.
constexpr uint8_t kBandHeader = 1;
constexpr uint8_t kBandFooter = 2;
uint8_t updateSetupTimers(DisplayManager &d, SetupView &view, uint32_t nowMs);

// How many degraded notes the header rotates through (0, 1 or 2).
int degradedCount(const SetupView &view);

// Header band (y 0..26): "LIGHT BRUSH" and the degraded note for nowMs, or
// the battery label.
void drawSetupHeader(DisplayManager &d, const SetupView &view, uint32_t nowMs);
// Body band (y 26..146): preview, info line, result line.
void drawSetupBody(DisplayManager &d, const SetupView &view);
// Footer band (y 146..172): the note, or the hint and the source counter.
void drawSetupFooter(DisplayManager &d, const SetupView &view);
// The whole screen: canvasClear() and the three bands.
void drawSetup(DisplayManager &d, const SetupView &view, uint32_t nowMs);

// "Label: Value" rows for the options list (renderMenu draws them in caps).
std::vector<String> optionRows(const Settings &settings, const PacePlan &plan);

// What a deliberate tap on an options row did.
enum class OptionResult : uint8_t {
  Changed,    // a value toggled and was stored
  NotSaved,   // toggled, but the store failed: it applies until power off
  Refused,    // nothing to change (Pace without a gyro)
  EditText,   // the Text row: open the keyboard
  Back,
};
// Toggles or cycles the setting behind a value row and stores it.
OptionResult applyOption(Settings &settings, Preferences &prefs, size_t row, bool gyroOk);

// Records a finished pass as the latest take and returns its verdict.
Verdict recordTake(SetupView &view, SweepState state, const SweepStats &stats);
// The Serial line at arm.
void logArm(const Settings &settings, const PacePlan &plan, int columns);
// The one Serial line per take; lat matches each photo to its latency.
void logTake(const SetupView &view, uint16_t latencyMs, uint32_t maxFlushUs, float imuHz);

// Feeds a touch event to the tracker; true, with the gesture, on release.
bool touchReleased(core::TouchTracker &tracker, const Input::Event &event, uint32_t nowMs,
                   core::TouchGesture &gesture);

// TEXT, RAINBOW, COMET, TEST CARD.
const char *sourceName(Source source);

}  // namespace lab::lightbrush
