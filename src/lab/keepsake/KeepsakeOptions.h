#pragma once

#include <Preferences.h>

#include "display/DisplayManager.h"
#include "input/Input.h"
#include "lab/LabListMenu.h"
#include "lab/core/Cues.h"
#include "lab/core/TouchGesture.h"
#include "lab/keepsake/KeepsakeDeckView.h"

namespace lab::keepsake {

// One cue through lab::sound when Keep sound is on; the queue is cleared first
// for Tick and Confirm, so the feedback is never stale.
void playCue(bool soundOn, core::Cue c);

// The deck's options list (lab::ListMenu): Shake to keep, Knock to keep, Keep
// sound, Back. It opens on the first row; a toggle needs a deliberate tap and
// answers with a cue and, when there is something to say, a footer note.
class KeepsakeOptions {
 public:
  void open(Preferences &prefs);
  // release: the finished touch, or nullptr. tapOk: the tap guard lets taps
  // through. Returns false when Back was chosen.
  bool onTouch(Preferences &prefs, const Input::Event &event, const core::TouchGesture *release,
               bool tapOk, uint32_t nowMs, DisplayManager &d);
  void update(uint32_t nowMs, DisplayManager &d);
  // The list, and its note in the footer band (free under four rows).
  void render(DisplayManager &d);

 private:
  ListMenu menu_;
  FooterNote note_;
};

}  // namespace lab::keepsake
