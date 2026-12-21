#include "lab/keepsake/ReturnPointPrefs.h"

#include "lab/keepsake/KeepsakePrefs.h"

namespace lab::keepsake {

namespace {

// The five keys the return point used before it became one blob.
constexpr const char *kLegacyKeys[] = {"ks_o_path", "ks_o_idx", "ks_d_path", "ks_d_idx", "ks_j_idx"};

void removeLegacyKeys(Preferences &prefs) {
  for (const char *key : kLegacyKeys) {
    if (prefs.isKey(key) && !prefs.remove(key)) {
      Serial.printf("[keepsake] could not remove the old key %s\n", key);
    }
  }
}

}  // namespace

bool loadReturnPoint(Preferences &prefs, ReturnPoint &point) {
  point = ReturnPoint{};
  if (!prefs.isKey(kPrefReturn)) {
    return false;
  }
  if (prefs.getBytesLength(kPrefReturn) != sizeof(ReturnPoint) ||
      prefs.getBytes(kPrefReturn, &point, sizeof(point)) != sizeof(ReturnPoint) ||
      !returnPointValid(point)) {
    Serial.println("[keepsake] stored return point is unusable; ignoring it");
    point = ReturnPoint{};
    return false;
  }
  return true;
}

bool saveReturnPoint(Preferences &prefs, const ReturnPoint &point) {
  removeLegacyKeys(prefs);
  if (prefs.putBytes(kPrefReturn, &point, sizeof(point)) != sizeof(point)) {
    Serial.println("[keepsake] could not store the return point");
    return false;
  }
  return true;
}

void clearReturnPoint(Preferences &prefs) {
  removeLegacyKeys(prefs);
  if (prefs.isKey(kPrefReturn) && !prefs.remove(kPrefReturn)) {
    Serial.println("[keepsake] could not clear the return point");
  }
}

bool storeJumpPoint(Host &host, const KeepRecord &keep, ReturnPoint &point, bool &stored) {
  String path;
  uint32_t index = 0;
  stored = false;
  if (!host.currentPosition(path, index) || path.length() >= sizeof(point.origPath)) {
    return true;
  }
  point = ReturnPoint{};
  point.version = kReturnPointVersion;
  strlcpy(point.origPath, path.c_str(), sizeof(point.origPath));
  point.origIndex = index;
  point.origPercent = host.reader().progressPercent;
  strlcpy(point.destPath, keep.bookPath, sizeof(point.destPath));
  point.destSaved = host.savedPositionFor(keep.bookPath);
  point.jumpIndex = keep.wordIndex;
  stored = saveReturnPoint(host.prefs(), point);
  return stored;
}

}  // namespace lab::keepsake
