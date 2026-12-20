#pragma once

#include <Arduino.h>
#include <Preferences.h>

#include "lab/lightbrush/core/PaintPlan.h"

// What the Light Brush setup screen stores (NVS namespace "rsvp", prefix lb_).
namespace lab::lightbrush {

constexpr const char *kPrefText = "lb_text";      // string, upper case, at most kMaxTextChars
constexpr const char *kPrefSource = "lb_src";     // uchar: Source
constexpr const char *kPrefPace = "lb_pace";      // uchar: Pace
constexpr const char *kPrefSlit = "lb_slit";      // uchar: 0 thin, 1 mid
constexpr const char *kPrefSweep = "lb_sweep";    // uchar: 0 = 70 degrees, 1 = 90
constexpr const char *kPrefColour = "lb_color";   // uchar: 0 white, 1 rainbow by column
constexpr const char *kPrefMirror = "lb_mirror";  // bool: paint the last column first
constexpr const char *kPrefFlip = "lb_flip";      // bool: swap which end is the top
constexpr const char *kPrefGrip = "lb_grip";      // bool: keep the hand end black

constexpr const char *kDefaultText = "HELLO";

struct Settings {
  String text = kDefaultText;
  Source source = Source::Text;
  Pace pace = Pace::Gyro;
  bool slitMid = false;
  bool sweepWide = false;
  bool rainbow = false;
  bool mirror = false;
  bool flip = false;
  bool grip = true;

  // Reads every key; a missing or out-of-range value keeps its default.
  void load(Preferences &prefs);

  int slitPx() const { return slitMid ? kSlitMidPx : kSlitThinPx; }
  float sweepDeg() const { return sweepWide ? kSweepDegWide : kSweepDegDefault; }
};

// Each returns false (after a Serial line) when the value could not be stored;
// the caller shows that on screen.
bool saveText(Preferences &prefs, const String &text);
bool saveChoice(Preferences &prefs, const char *key, uint8_t value);
bool saveFlag(Preferences &prefs, const char *key, bool value);

const char *sourceLabel(Source source);
const char *paceLabel(Pace pace);

}  // namespace lab::lightbrush
