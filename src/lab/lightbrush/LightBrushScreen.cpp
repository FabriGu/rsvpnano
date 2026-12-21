#include "lab/lightbrush/LightBrushScreen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "lab/lightbrush/core/Patterns.h"
#include "lab/lightbrush/core/ResultLine.h"
#include "lab/ui/LabUi.h"

namespace lab::lightbrush {

namespace {

constexpr char kTitle[] = "LIGHT BRUSH";
constexpr char kFooterHint[] = "TAP TO PAINT - SWIPE UP FOR OPTIONS";
constexpr char kTimedDirection[] = "YOUR RIGHT TO LEFT";
constexpr char kTimedDirectionMirrored[] = "YOUR LEFT TO RIGHT";
static_assert(core::tinyTextOk(kTitle), "tiny font");
static_assert(core::tinyTextOk(kFooterHint), "tiny font");
static_assert(core::tinyTextOk(kTimedDirection), "tiny font");
static_assert(core::tinyTextOk(kTimedDirectionMirrored), "tiny font");

// The preview: a panel-off rect in body rows 0..2, the strip centred in it.
constexpr int kPreviewTop = ui::bodyRowY(0);           // 30
constexpr int kPreviewBottom = ui::bodyRowY(3) - 8;    // 88
constexpr int kPreviewMaxW = 600;
constexpr int kPreviewMinCell = 3;
constexpr int kPreviewMaxCell = 8;
constexpr int kPreviewRowGapMinCell = 4;  // cells this big get a 1 px gap between rows
static_assert(kStripRows * kPreviewMaxCell <= kPreviewBottom - kPreviewTop, "preview must fit its rect");
constexpr int kInfoY = ui::bodyRowY(3);    // 96
constexpr int kResultY = ui::bodyRowY(4);  // 118

void drawPreview(DisplayManager &d, const Strip &strip) {
  d.canvasFillRect(ui::kMarginX, kPreviewTop, ui::kRightX - ui::kMarginX, kPreviewBottom - kPreviewTop, kBlack);
  if (strip.columns <= 0) {
    return;
  }
  const int cell = std::clamp(kPreviewMaxW / strip.columns, kPreviewMinCell, kPreviewMaxCell);
  const int rowGap = cell >= kPreviewRowGapMinCell ? 1 : 0;
  const int x0 = (ui::kScreenW - strip.columns * cell) / 2;
  const int y0 = kPreviewTop + (kPreviewBottom - kPreviewTop - kStripRows * cell) / 2;
  // Column 0 at the left and row 0 at the top: how the photo will read.
  for (int column = 0; column < strip.columns; ++column) {
    for (int row = 0; row < kStripRows; ++row) {
      const uint16_t color = strip.at(column, row);
      if (color != kBlack) {
        d.canvasFillRect(x0 + column * cell, y0 + row * cell, cell, cell - rowGap, color);
      }
    }
  }
}

void drawInfo(DisplayManager &d, const SetupView &view) {
  const Settings &settings = *view.settings;
  char line[64];
  if (planPace(settings.pace, view.gyroOk).pace == Pace::Gyro) {
    std::snprintf(line, sizeof(line), "%s  SWING %ld DEG  GYRO", sourceName(settings.source),
                  std::lround(sweepDegFor(view.strip->columns, settings.wide)));
  } else {
    std::snprintf(line, sizeof(line), "%s  TIMED %lu S  %s", sourceName(settings.source),
                  static_cast<unsigned long>(kTimedMs / 1000),
                  settings.mirror ? kTimedDirectionMirrored : kTimedDirection);
  }
  ui::textCentered(d, line, kInfoY, d.themeWord());
}

void drawResult(DisplayManager &d, const SetupView &view) {
  if (view.problem != nullptr) {
    ui::textCentered(d, view.problem, kResultY, d.themeFocus());
    return;
  }
  if (!view.hasTake) {
    ui::textCentered(d, kResultHint, kResultY, d.themeDim());
    return;
  }
  char line[kResultMaxChars + 1];
  formatResult(view.verdict, view.stats, view.take, line, sizeof(line));
  const bool advice = view.verdict == Verdict::TooFast || view.verdict == Verdict::Wider ||
                      view.verdict == Verdict::NoSweep;
  ui::textCentered(d, line, kResultY, advice ? d.themeFocus() : d.themeWord());
}

const char *onOff(bool on) { return on ? "On" : "Off"; }

}  // namespace

const char *sourceName(Source source) {
  switch (source) {
    case Source::Rainbow: return "RAINBOW";
    case Source::Comet: return "COMET";
    case Source::TestCard: return "TEST CARD";
    case Source::Text:
    default: return "TEXT";
  }
}

int degradedCount(const SetupView &view) { return (view.gyroOk ? 0 : 1) + (view.soundOk ? 0 : 1); }

void drawSetupHeader(DisplayManager &d, const SetupView &view, uint32_t nowMs) {
  const int count = degradedCount(view);
  if (count == 0) {
    ui::header(d, kTitle);
    return;
  }
  const bool both = count == 2;
  const bool showGyro = !view.gyroOk && (!both || (nowMs / kDegradedRotateMs) % 2 == 0);
  ui::header(d, kTitle, showGyro ? kNoteNoGyro : kNoteNoSpeaker, d.themeFocus());
}

void drawSetupBody(DisplayManager &d, const SetupView &view) {
  d.canvasFillRect(0, ui::kBodyTop, ui::kScreenW, ui::kBodyBottom - ui::kBodyTop, d.themeBackground());
  drawPreview(d, *view.strip);
  drawInfo(d, view);
  drawResult(d, view);
}

void drawSetupFooter(DisplayManager &d, const SetupView &view) {
  if (view.note != nullptr && view.noteProblem) {
    ui::footerNote(d, view.note, true);
    return;
  }
  if (view.note != nullptr) {
    // Informational: dim (footerNote draws confirmations in ink).
    d.canvasFillRect(0, ui::kFooterTop, ui::kScreenW, ui::kScreenH - ui::kFooterTop, d.themeBackground());
    ui::textCentered(d, view.note, ui::kFooterTextY, d.themeDim());
    return;
  }
  char counter[8];
  std::snprintf(counter, sizeof(counter), "%d/%d", static_cast<int>(view.settings->source) + 1,
                static_cast<int>(Source::Count));
  ui::footer(d, kFooterHint, d.themeDim(), counter);
}

void setNote(SetupView &view, const char *note, bool problem, uint32_t nowMs) {
  view.note = note;
  view.noteProblem = problem;
  view.noteUntilMs = nowMs + (problem ? ui::kProblemNoteMs : ui::kNoteMs);
}

uint8_t updateSetupTimers(DisplayManager &d, SetupView &view, uint32_t nowMs) {
  uint8_t bands = 0;
  if (view.note != nullptr && static_cast<int32_t>(nowMs - view.noteUntilMs) >= 0) {
    view.note = nullptr;
    drawSetupFooter(d, view);
    bands |= kBandFooter;
  }
  const uint32_t slot = nowMs / kDegradedRotateMs;
  if (degradedCount(view) == 2 && slot != view.headerSlot) {
    view.headerSlot = slot;
    drawSetupHeader(d, view, nowMs);
    bands |= kBandHeader;
  }
  return bands;
}

void drawSetup(DisplayManager &d, const SetupView &view, uint32_t nowMs) {
  d.canvasClear();
  drawSetupHeader(d, view, nowMs);
  drawSetupBody(d, view);
  drawSetupFooter(d, view);
}

std::vector<String> optionRows(const Settings &settings, const PacePlan &plan) {
  std::vector<String> rows;
  rows.push_back(String("Text: ") + settings.text);
  if (plan.reason == PaceReason::NoGyro) {
    rows.push_back("Pace: Timed (no gyro)");
  } else if (settings.pace == Pace::Timed) {
    rows.push_back(String("Pace: Timed ") + String(static_cast<unsigned long>(kTimedMs / 1000)) + " s");
  } else {
    rows.push_back("Pace: Gyro");
  }
  rows.push_back(String("Colour: ") + (settings.rainbow ? "Rainbow" : "White"));
  rows.push_back(String("Width: ") + (settings.wide ? "Wide" : "Normal"));
  rows.push_back(String("Slit: ") + (settings.slitMid ? "Wide" : "Thin"));
  rows.push_back(String("Latency: ") + String(static_cast<unsigned>(settings.latencyMs())) + " ms");
  rows.push_back(String("Mirror: ") + onOff(settings.mirror));
  rows.push_back(String("Flip top end: ") + onOff(settings.flip));
  rows.push_back("Back");
  return rows;
}

OptionResult applyOption(Settings &settings, Preferences &prefs, size_t row, bool gyroOk) {
  bool saved = true;
  switch (row) {
    case OptText: return OptionResult::EditText;
    case OptPace:
      if (!gyroOk) {
        return OptionResult::Refused;  // timed is the only pace
      }
      settings.pace = settings.pace == Pace::Gyro ? Pace::Timed : Pace::Gyro;
      saved = saveChoice(prefs, kPrefPace, static_cast<uint8_t>(settings.pace));
      break;
    case OptColor:
      settings.rainbow = !settings.rainbow;
      saved = saveFlag(prefs, kPrefColor, settings.rainbow);
      break;
    case OptWidth:
      settings.wide = !settings.wide;
      saved = saveFlag(prefs, kPrefWide, settings.wide);
      break;
    case OptSlit:
      settings.slitMid = !settings.slitMid;
      saved = saveFlag(prefs, kPrefSlit, settings.slitMid);
      break;
    case OptLatency:
      settings.latencyIndex = static_cast<uint8_t>((settings.latencyIndex + 1) % kLatencyStepCount);
      saved = saveChoice(prefs, kPrefLatency, settings.latencyIndex);
      break;
    case OptMirror:
      settings.mirror = !settings.mirror;
      saved = saveFlag(prefs, kPrefMirror, settings.mirror);
      break;
    case OptFlip:
      settings.flip = !settings.flip;
      saved = saveFlag(prefs, kPrefFlip, settings.flip);
      break;
    case OptBack:
    default: return OptionResult::Back;
  }
  return saved ? OptionResult::Changed : OptionResult::NotSaved;
}

Verdict recordTake(SetupView &view, SweepState state, const SweepStats &stats) {
  view.stats = stats;
  view.verdict = verdictFor(state, stats);
  view.hasTake = true;
  ++view.take;
  return view.verdict;
}

void logArm(const Settings &settings, const PacePlan &plan, int columns) {
  Serial.printf("[lab-brush] armed source=%s pace=%s cols=%d sweep=%ld slit=%d lat=%u\n",
                sourceName(settings.source), plan.pace == Pace::Gyro ? "gyro" : "timed", columns,
                std::lround(sweepDegFor(columns, settings.wide)), settings.slitPx(),
                static_cast<unsigned>(settings.latencyMs()));
}

void logTake(const SetupView &view, uint16_t latencyMs, uint32_t maxFlushUs, float imuHz) {
  const SweepStats &stats = view.stats;
  Serial.printf("[lab-brush] take %d: %s %lu ms %ld deg %d/%d cols dir %+d lat %u flush %lu us imu %ld Hz\n",
                view.take, verdictWord(view.verdict), static_cast<unsigned long>(stats.durationMs),
                std::lround(stats.sweptDeg), stats.columnsShown, stats.columns, stats.direction,
                static_cast<unsigned>(latencyMs), static_cast<unsigned long>(maxFlushUs), std::lround(imuHz));
}

bool touchReleased(core::TouchTracker &tracker, const Input::Event &event, uint32_t nowMs,
                   core::TouchGesture &gesture) {
  if (event.gesture == Input::Gesture::TouchStart) {
    tracker.start(event.x, event.y, nowMs);
  } else if (event.gesture == Input::Gesture::TouchMove) {
    tracker.move(event.x, event.y);
  } else if (Input::isTouchReleaseGesture(event.gesture) && tracker.active()) {
    gesture = tracker.release(event.x, event.y, nowMs);
    return true;
  }
  return false;
}

}  // namespace lab::lightbrush
