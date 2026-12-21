#include "lab/lightbrush/LightBrushSettings.h"

#include "lab/lightbrush/core/TextStrip.h"

namespace lab::lightbrush {

void Settings::load(Preferences &prefs) {
  *this = Settings();

  // isKey first: getString on a missing key logs an NVS error every time.
  if (prefs.isKey(kPrefText)) {
    char clean[kMaxTextChars + 1];
    if (normalizeText(prefs.getString(kPrefText, kDefaultText).c_str(), clean, sizeof(clean)) > 0) {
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
  const uint8_t storedLatency = prefs.getUChar(kPrefLatency, kLatencyDefaultIndex);
  if (storedLatency < kLatencyStepCount) {
    latencyIndex = storedLatency;
  }
  rainbow = prefs.getBool(kPrefColor, false);
  slitMid = prefs.getBool(kPrefSlit, false);
  wide = prefs.getBool(kPrefWide, false);
  mirror = prefs.getBool(kPrefMirror, false);
  flip = prefs.getBool(kPrefFlip, false);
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

TextResult applyText(Settings &settings, Preferences &prefs, const String &value) {
  char clean[kMaxTextChars + 1];
  if (normalizeText(value.c_str(), clean, sizeof(clean)) == 0) {
    return TextResult::Empty;
  }
  settings.text = clean;
  bool saved = saveText(prefs, settings.text);
  if (settings.source != Source::Text) {
    settings.source = Source::Text;
    saved = saveChoice(prefs, kPrefSource, static_cast<uint8_t>(settings.source)) && saved;
  }
  return saved ? TextResult::Saved : TextResult::NotSaved;
}

bool stepSource(Settings &settings, Preferences &prefs, int step) {
  const int count = static_cast<int>(Source::Count);
  settings.source = static_cast<Source>((static_cast<int>(settings.source) + step % count + count) % count);
  return saveChoice(prefs, kPrefSource, static_cast<uint8_t>(settings.source));
}

}  // namespace lab::lightbrush
