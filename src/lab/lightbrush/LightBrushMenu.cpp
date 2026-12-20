#include "lab/lightbrush/LightBrushMenu.h"

#include <cstdio>

namespace lab::lightbrush {

String statusLine(const String &notice, bool hasStats, const SweepStats &stats) {
  if (!notice.isEmpty()) {
    return notice;
  }
  if (!hasStats) {
    return kHintDefault;
  }
  char line[64];
  const unsigned tenths = static_cast<unsigned>((stats.durationMs + 50) / 100);
  if (stats.timed) {
    std::snprintf(line, sizeof(line), "LAST SWEEP %u.%u S  TIMED  %d/%d COLS", tenths / 10, tenths % 10,
                  stats.columnsShown, stats.columns);
  } else {
    // Fewer columns than the picture has: the sweep outran the display.
    const bool tooFast = static_cast<float>(stats.columnsShown) < kGoodCoverage * static_cast<float>(stats.columns);
    std::snprintf(line, sizeof(line), "LAST SWEEP %u.%u S  %d DEG  %d/%d COLS%s", tenths / 10, tenths % 10,
                  static_cast<int>(stats.sweptDeg + 0.5f), stats.columnsShown, stats.columns,
                  tooFast ? " - SLOWER" : "");
  }
  return line;
}

std::vector<String> mainRows(const Settings &settings, const SetupView &view) {
  std::vector<String> items;
  // Only the latched direction paints, so the text reads the right way round
  // for one sweep direction; Mirror is for the other.
  items.push_back(settings.mirror ? "PAINT - sweep right to left as the camera sees it"
                                  : "PAINT - sweep left to right as the camera sees it");
  items.push_back(String("Text: ") + settings.text);

  String source = String("Source: ") + sourceLabel(settings.source);
  if (settings.source == Source::BookLine) {
    source += view.bookPreview.isEmpty() ? String(" (no book text)") : String(" - ") + view.bookPreview;
  }
  items.push_back(source);

  String pace = String("Pace: ") + paceLabel(view.plan.pace);
  if (view.plan.reason == PaceReason::LongText) {
    pace += " (text over 12 letters)";
  } else if (view.plan.reason == PaceReason::BookLine) {
    pace += " (book line)";
  } else if (!view.gyroOk) {
    pace += String(" (") + kNoticeNoGyro + ")";
  }
  items.push_back(pace);

  items.push_back("Advanced");
  // A missing speaker is said here, where it stays visible after a pass.
  items.push_back(view.soundFailed ? "Back (BOOT paints; no speaker: watch red flashes)"
                                   : "Back (BOOT button paints)");
  items.push_back(view.status);
  return items;
}

std::vector<String> advancedRows(const Settings &settings) {
  std::vector<String> items;
  items.push_back(String("Slit: ") + (settings.slitMid ? "Mid 48 px" : "Thin 16 px"));
  items.push_back(String("Sweep: ") + (settings.sweepWide ? "90 deg" : "70 deg"));
  items.push_back(String("Colour: ") + (settings.rainbow ? "Rainbow" : "White"));
  items.push_back(String("Mirror: ") + (settings.mirror ? "On (sweep right to left)" : "Off (sweep left to right)"));
  items.push_back(String("Flip top end: ") + (settings.flip ? "On" : "Off"));
  items.push_back(String("Grip inset: ") + (settings.grip ? "On (hand end stays dark)" : "Off"));
  items.push_back("Back");
  return items;
}

bool toggleAdvanced(Settings &settings, Preferences &prefs, size_t row) {
  switch (row) {
    case AdvSlit:
      settings.slitMid = !settings.slitMid;
      return saveChoice(prefs, kPrefSlit, settings.slitMid ? 1 : 0);
    case AdvSweep:
      settings.sweepWide = !settings.sweepWide;
      return saveChoice(prefs, kPrefSweep, settings.sweepWide ? 1 : 0);
    case AdvColour:
      settings.rainbow = !settings.rainbow;
      return saveChoice(prefs, kPrefColour, settings.rainbow ? 1 : 0);
    case AdvMirror:
      settings.mirror = !settings.mirror;
      return saveFlag(prefs, kPrefMirror, settings.mirror);
    case AdvFlip:
      settings.flip = !settings.flip;
      return saveFlag(prefs, kPrefFlip, settings.flip);
    case AdvGrip:
      settings.grip = !settings.grip;
      return saveFlag(prefs, kPrefGrip, settings.grip);
    default:
      return true;
  }
}

}  // namespace lab::lightbrush
