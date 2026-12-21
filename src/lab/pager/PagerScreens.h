#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/pager/PagerNet.h"
#include "lab/pager/PagerSession.h"

// Everything the Pager draws, on the lab::ui grid (docs/lab-style.md): header
// y 0..26, body 26..146, footer 146..172. These draw into the canvas and never
// flush; PagerMode flushes the band that changed.
namespace lab::pager::screens {

// Whatever the presenter says should be on screen now (not the list, not a
// notice).
void draw(DisplayManager &display, const PagerSession &session, const PagerNet &net,
          uint32_t nowMs);
// "CONNECTING", the network name and 0..3 dots.
void connecting(DisplayManager &display, const char *ssid, int dots);
// An all-black frame, sent before the backlight goes off face-down.
void dark(DisplayManager &display);

}  // namespace lab::pager::screens
