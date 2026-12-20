#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/pager/PagerNet.h"
#include "lab/pager/PagerSession.h"

// Turns the session's state into one of the screens in PagerScreens.h.
namespace lab::pager::views {

constexpr uint32_t kAskFlashBlinkMs = 150;  // blink of the half that was just chosen

// Draws whatever the presenter says should be on screen now.
void draw(DisplayManager &display, const PagerSession &session, const PagerNet &net,
          uint32_t nowMs);

// "2M AGO", or "" when the age cannot be known (a message from an earlier
// session while the clock is not set).
void formatAge(const Message &message, uint32_t nowMs, char *out, size_t cap);

}  // namespace lab::pager::views
