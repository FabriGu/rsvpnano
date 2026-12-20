// Owned by the Lab "keepsake" pick. The foundation ships this stub so the Lab
// list has a row, the reader has a (no-op) hook and the "Quotes" screensaver
// falls back to Life; the pick replaces this file (and adds its own files in
// this folder).
#include "lab/LabModes.h"
#include "lab/StubMode.h"

namespace lab {

Mode &keepsakeMode() {
  static StubMode mode("keepsake", "Keepsakes");
  return mode;
}

ReaderHook &keepsakeReaderHook() {
  static NullReaderHook hook;
  return hook;
}

StandbyFace &keepsakeStandbyFace() {
  static NullStandbyFace face;
  return face;
}

}  // namespace lab
