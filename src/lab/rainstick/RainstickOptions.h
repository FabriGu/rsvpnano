#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "input/Input.h"
#include "lab/LabListMenu.h"
#include "lab/core/TouchGesture.h"

// The Rainstick options list: "Sound: <material>", "Timer: <duration>",
// "Back", a standard lab::ListMenu drawn by renderMenu. It only reports what
// the touch meant; the mode changes the settings and saves them.
namespace lab::rainstick {

class RainstickOptions {
 public:
  enum class Action : uint8_t { None, Moved, Sound, Timer, Back };

  // Opens on Sound (the first real row) and starts the tap guard.
  void open(uint8_t material, uint8_t timerIndex, uint32_t nowMs);
  // Rewrites the rows after a value changed, keeping the selection.
  void setValues(uint8_t material, uint8_t timerIndex);
  // A vertical swipe moves one row; only a deliberate tap acts on a row.
  Action onTouch(const Input::Event &event, uint32_t nowMs);
  // The list, then note (if any) as an accent footer note.
  void render(DisplayManager &display, const String &note);

 private:
  ListMenu menu_;
  core::TouchTracker tracker_;  // times the touch for isDeliberateTap
  core::TapGuard guard_;
};

}  // namespace lab::rainstick
