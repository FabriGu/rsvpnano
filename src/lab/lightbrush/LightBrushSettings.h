#pragma once

#include <Arduino.h>
#include <Preferences.h>

#include "lab/lightbrush/core/LightBrushTuning.h"
#include "lab/lightbrush/core/PaintPlan.h"

// What Light Brush stores (NVS namespace "rsvp", prefix lb_).
namespace lab::lightbrush {

constexpr const char *kPrefText = "lb_text";      // string, upper case, at most kMaxTextChars
constexpr const char *kPrefSource = "lb_src";     // uchar: Source
constexpr const char *kPrefPace = "lb_pace";      // uchar: Pace
constexpr const char *kPrefLatency = "lb_lat";    // uchar: index into kLatencyStepsMs
constexpr const char *kPrefColor = "lb_color";    // bool: rainbow by column (text only)
constexpr const char *kPrefSlit = "lb_slit";      // bool: the wide slit
constexpr const char *kPrefWide = "lb_wide";      // bool: kWidePitchDeg per column
constexpr const char *kPrefMirror = "lb_mirror";  // bool: swap the column order
constexpr const char *kPrefFlip = "lb_flip";      // bool: swap which end is the top

constexpr const char *kDefaultText = "HELLO";

struct Settings {
  String text = kDefaultText;
  Source source = Source::Text;
  Pace pace = Pace::Gyro;
  uint8_t latencyIndex = kLatencyDefaultIndex;
  bool rainbow = false;
  bool slitMid = false;
  bool wide = false;
  bool mirror = false;
  bool flip = false;

  // Reads every key; a missing or out-of-range value keeps its default.
  void load(Preferences &prefs);

  int slitPx() const { return slitMid ? kSlitMidPx : kSlitThinPx; }
  uint16_t latencyMs() const { return kLatencyStepsMs[latencyIndex]; }
};

// Each returns false (after a Serial line) when the value could not be stored;
// the caller shows that on screen.
bool saveText(Preferences &prefs, const String &text);
bool saveChoice(Preferences &prefs, const char *key, uint8_t value);  // lb_src, lb_pace, lb_lat
bool saveFlag(Preferences &prefs, const char *key, bool value);       // every bool

// The next (step 1) or previous (step -1) source, stored. False when the
// store failed (the change still applies until power off).
bool stepSource(Settings &settings, Preferences &prefs, int step);

enum class TextResult : uint8_t { Empty, Saved, NotSaved };
// A typed text: normalized, stored, and the source switched to Text (typing a
// text means wanting to paint it). Empty input keeps the old text.
TextResult applyText(Settings &settings, Preferences &prefs, const String &value);

}  // namespace lab::lightbrush
