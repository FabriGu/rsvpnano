#pragma once

#include <Preferences.h>

#include "lab/LabMode.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/ReturnPoint.h"

// The return point in preferences: one blob, ks_ret (KeepsakePrefs.h).
namespace lab::keepsake {

// False (point left empty) when there is none, or the blob has the wrong size
// or version (then it is ignored, and the next save replaces it).
bool loadReturnPoint(Preferences &prefs, ReturnPoint &point);
bool saveReturnPoint(Preferences &prefs, const ReturnPoint &point);
void clearReturnPoint(Preferences &prefs);

// Before a jump to `keep`: stores where the reader is (book, word, percent),
// the keep's book with its saved place now, and the keep's word, over any
// older point. With no SD book open there is no place to lose: nothing is
// stored (stored = false) and that is not a failure. False: not saved.
bool storeJumpPoint(Host &host, const KeepRecord &keep, ReturnPoint &point, bool &stored);

}  // namespace lab::keepsake
