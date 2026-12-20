// Owned by the Lab "light-brush" pick. The foundation ships this stub so the Lab list has
// a row; the pick replaces this file (and adds its own files in this folder).
#include "lab/LabModes.h"
#include "lab/StubMode.h"

namespace lab {

Mode &lightBrushMode() {
  static StubMode mode("lightbrush", "Light Brush");
  return mode;
}

}  // namespace lab
