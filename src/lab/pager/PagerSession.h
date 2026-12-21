#pragma once

#include <Arduino.h>

#include "lab/hal/MotionSensor.h"
#include "lab/pager/core/AskState.h"
#include "lab/pager/core/FlipDetector.h"
#include "lab/pager/core/MessageQueue.h"
#include "lab/pager/core/MeterBoard.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/Presenter.h"

namespace lab::pager {

constexpr const char *kPrefZSign = "pg_zsign";  // char: sign of az with the screen up, 0 = unknown

// Everything one Pager session knows, shared by the mode (which feeds it from
// the sensors and draws it) and the HTTP handlers (which feed it from the
// network and report it). One static instance; main loop only.
struct PagerSession {
  // The one clock of this loop pass: PagerMode::update reads millis() once and
  // stores it here before the HTTP handlers run, and every handler stamps with
  // it. (A second read in the same pass is later, so an "elapsed" between the
  // two would underflow to 49 days and expire what just arrived.)
  uint32_t nowMs = 0;

  MessageQueue queue;
  MeterBoard meters;
  AskState ask;
  Presenter presenter{queue, meters, ask};
  FlipDetector flip;
  RaiseDetector raise;

  // "" = no key: requests are not checked (see /config/pager.conf).
  char accessKey[kMaxKeyChars + 1] = {};

  // For /debug.
  MotionSample lastSample;
  bool haveSample = false;
  float lastLongAxisG = 0.0f;
  bool imuOk = false;
  bool speakerOk = false;
  bool tinySetOk = true;  // core::inTinySet agrees with the display's glyph table
  bool clockWrittenToRtc = false;

  // A problem the options list could not show itself (it closes): the idle
  // footer shows it in accent for ui::kProblemNoteMs, ahead of the rotation.
  const char *problemNote = nullptr;
  uint32_t problemNoteSinceMs = 0;
  void showProblem(const char *note, uint32_t now) {
    problemNote = note;
    problemNoteSinceMs = now;
  }
};

}  // namespace lab::pager
