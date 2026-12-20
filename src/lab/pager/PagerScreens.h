#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/pager/core/AskState.h"
#include "lab/pager/core/MessageQueue.h"
#include "lab/pager/core/MeterBoard.h"

// Everything the Pager draws, on the Lab canvas (640 x 172). Each function
// paints a whole frame and flushes it.
namespace lab::pager::screens {

// The corner every screen shares, so silence can be trusted: a blinking dot
// while the bar is reachable, "OFFLINE" when it is not.
struct Link {
  bool online = false;
  bool beat = false;  // heartbeat phase (toggles once a second)
  bool dnd = false;   // the menu's do-not-disturb is on
};

struct IdleModel {
  Link link;
  const char *hostName = "";    // "rsvp-bar"
  const char *ip = "";          // "" until first connected
  size_t unread = 0;
  size_t waiting = 0;           // held back by do-not-disturb
  const char *lastLine = "";    // "LAST: BUILD IS GREEN - 2M AGO", or ""
  const char *note = "";        // one line of trouble: no card, no clock, ...
  bool noteIsProblem = false;
};

struct CardModel {
  Link link;
  bool inverted = false;       // urgent pulse phase
  bool urgent = false;
  size_t moreWords = 0;        // words beyond the headline (0 = it is all there)
  size_t waiting = 0;          // other cards behind this one
  const char *age = "";        // "2M AGO" or ""; shown when nothing is waiting
};

// A centred two-line status ("CONNECTING" / the network name).
void notice(DisplayManager &display, const char *line1, const char *line2);
void idle(DisplayManager &display, const IdleModel &model);
void card(DisplayManager &display, const Message &message, const CardModel &model);
// "5 NEW" with a line underneath.
void newCount(DisplayManager &display, size_t total, const char *hint, const Link &link);
void replayWord(DisplayManager &display, const char *word, size_t index, size_t wordCount);
void meters(DisplayManager &display, const MeterBoard &board, uint32_t nowMs, const Link &link);
// flashSide: the chosen half (0 / 1) or -1; flashOn: its blink phase.
void ask(DisplayManager &display, const AskState &ask, uint32_t nowMs, int flashSide, bool flashOn);
void calibrate(DisplayManager &display, bool flatNow);
// An all-black frame, sent before the backlight goes off face-down.
void dark(DisplayManager &display);

}  // namespace lab::pager::screens
