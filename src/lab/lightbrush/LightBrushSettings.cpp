#include "lab/lightbrush/LightBrushSettings.h"

#include "lab/lightbrush/core/TextStrip.h"

namespace lab::lightbrush {

void Settings::load(Preferences &prefs) {
  *this = Settings();

  // isKey first: getString on a missing key logs an NVS error every time.
  if (prefs.isKey(kPrefText)) {
    char clean[kMaxTextChars + 1];
    if (normaliseText(prefs.getString(kPrefText, kDefaultText).c_str(), clean, sizeof(clean)) > 0) {
      text = clean;
    }
  }
  const uint8_t storedSource = prefs.getUChar(kPrefSource, static_cast<uint8_t>(Source::Text));
  if (storedSource < static_cast<uint8_t>(Source::Count)) {
    source = static_cast<Source>(storedSource);
  }
  const uint8_t storedPace = prefs.getUChar(kPrefPace, static_cast<uint8_t>(Pace::Gyro));
  if (storedPace < static_cast<uint8_t>(Pace::Count)) {
    pace = static_cast<Pace>(storedPace);
  }
  slitMid = prefs.getUChar(kPrefSlit, 0) == 1;
  sweepWide = prefs.getUChar(kPrefSweep, 0) == 1;
  rainbow = prefs.getUChar(kPrefColour, 0) == 1;
  mirror = prefs.getBool(kPrefMirror, false);
  flip = prefs.getBool(kPrefFlip, false);
  grip = prefs.getBool(kPrefGrip, true);
}

bool saveText(Preferences &prefs, const String &text) {
  if (prefs.putString(kPrefText, text) == 0) {
    Serial.printf("[lab-brush] could not save %s\n", kPrefText);
    return false;
  }
  return true;
}

bool saveChoice(Preferences &prefs, const char *key, uint8_t value) {
  if (prefs.putUChar(key, value) == 0) {
    Serial.printf("[lab-brush] could not save %s\n", key);
    return false;
  }
  return true;
}

bool saveFlag(Preferences &prefs, const char *key, bool value) {
  if (prefs.putBool(key, value) == 0) {
    Serial.printf("[lab-brush] could not save %s\n", key);
    return false;
  }
  return true;
}

const char *sourceLabel(Source source) {
  switch (source) {
    case Source::BookLine: return "Book line";
    case Source::Rainbow: return "Rainbow";
    case Source::Comet: return "Comet";
    case Source::TestCard: return "Test card";
    case Source::Text:
    default: return "Text";
  }
}

const char *paceLabel(Pace pace) {
  switch (pace) {
    case Pace::Timed3: return "Timed 3 s";
    case Pace::Timed6: return "Timed 6 s";
    case Pace::Gyro:
    default: return "Gyro";
  }
}

}  // namespace lab::lightbrush
