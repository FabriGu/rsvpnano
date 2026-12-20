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

// Everything one Pager session knows, shared by the mode (which feeds it from
// the sensors and draws it) and the HTTP handlers (which feed it from the
// network and report it). One static instance; main loop only.
struct PagerSession {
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
  bool imuOk = false;
  bool speakerOk = false;
  bool tinySetOk = true;  // core::inTinySet agrees with the display's glyph table
  bool clockWrittenToRtc = false;
};

}  // namespace lab::pager
