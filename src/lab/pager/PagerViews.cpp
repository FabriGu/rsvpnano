#include "lab/pager/PagerViews.h"

#include <cstdio>

#include "lab/hal/WallClock.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/PagerScreens.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/WordPacer.h"

namespace lab::pager::views {

namespace {

constexpr uint32_t kIdleNoteCycleMs = 4000;

screens::Link link(const PagerSession &session, const PagerNet &net, uint32_t nowMs) {
  screens::Link state;
  state.online = net.online();
  state.beat = ((nowMs / kSlowRedrawMs) & 1u) == 0;
  state.dnd = session.presenter.manualDnd();
  return state;
}

void renderCard(DisplayManager &display, const PagerSession &session, const PagerNet &net,
                const Message &message, uint32_t nowMs) {
  const Presenter &presenter = session.presenter;
  screens::CardModel model;
  model.link = link(session, net, nowMs);
  model.urgent = presenter.cardUrgent();
  model.inverted = model.urgent && ((nowMs / kUrgentPulseMs) & 1u) == 0;
  // Only promise more words when a tap really replays them.
  if (message.unread && !isStaticMessage(message.text)) {
    char headline[kHeadlineBufferSize];
    const size_t shown = cardHeadline(message.text, headline, sizeof(headline));
    const size_t words = countWords(message.text);
    model.moreWords = words > shown ? words - shown : 0;
  }
  model.waiting = session.queue.pendingCount();
  char age[20];
  formatAge(message, nowMs, age, sizeof(age));
  model.age = age;
  screens::card(display, message, model);
}

void renderIdle(DisplayManager &display, const PagerSession &session, const PagerNet &net,
                uint32_t nowMs) {
  screens::IdleModel model;
  model.link = link(session, net, nowMs);
  model.hostName = kHostName;
  model.ip = net.ip().c_str();
  model.unread = session.queue.unreadCount();
  model.waiting = session.queue.pendingCount();

  char last[64] = "";
  if (const Message *newest = session.queue.newest(0)) {
    char words[28];
    char age[20];
    firstWords(newest->text, 4, words, sizeof(words));
    formatAge(*newest, nowMs, age, sizeof(age));
    std::snprintf(last, sizeof(last), age[0] != '\0' ? "LAST: %s - %s" : "LAST: %s", words, age);
  }
  model.lastLine = last;

  // Everything that is not working gets said; with several, they take turns.
  const char *notes[6];
  size_t noteCount = 0;
  if (log::status() == log::Status::NoCard) {
    notes[noteCount++] = "NO SD CARD - HISTORY IS NOT SAVED";
  } else if (log::status() == log::Status::WriteFailed) {
    notes[noteCount++] = "SD WRITE FAILED - HISTORY IS NOT SAVED";
  }
  if (!session.speakerOk) {
    notes[noteCount++] = "SPEAKER UNAVAILABLE - NO SOUND";
  }
  if (!session.imuOk) {
    notes[noteCount++] = "NO MOTION SENSOR - TAP TO READ, DND IN THE MENU";
  } else if (!session.flip.calibrated()) {
    notes[noteCount++] = "FACE-DOWN DND NOT SET UP - REOPEN PAGER TO DO IT";
  }
  if (!net.mdnsUp() && net.online()) {
    notes[noteCount++] = "NAME LOOKUP (MDNS) FAILED - USE THE IP ADDRESS";
  }
  model.noteIsProblem = noteCount > 0;
  if (noteCount > 0) {
    model.note = notes[(nowMs / kIdleNoteCycleMs) % noteCount];
  } else if (session.accessKey[0] != '\0') {
    // No '=' here: the tiny font has no such glyph and would draw "K?KEY".
    model.note = "KEY REQUIRED: SEND IT AS THE K PARAMETER";
  } else if (!lab::clock::valid()) {
    model.note = "CLOCK NOT SET YET - AGES ONLY FOR THIS SESSION";
  }
  screens::idle(display, model);
}

}  // namespace

void formatAge(const Message &message, uint32_t nowMs, char *out, size_t cap) {
  out[0] = '\0';
  uint32_t seconds = 0;
  if (!messageAgeSeconds(message, nowMs, lab::clock::epochUtc(), seconds)) {
    return;  // from an earlier session and the clock is not set: no age rather than a wrong one
  }
  char duration[12];
  formatDuration(seconds, duration, sizeof(duration));
  std::snprintf(out, cap, "%s AGO", duration);
}

void draw(DisplayManager &display, const PagerSession &session, const PagerNet &net,
          uint32_t nowMs) {
  const Presenter &presenter = session.presenter;
  switch (presenter.view()) {
    case View::Dark:
      screens::dark(display);
      return;
    case View::Ask:
      screens::ask(display, session.ask, nowMs, presenter.askFlashSide(),
                   ((nowMs / kAskFlashBlinkMs) & 1u) == 0);
      return;
    case View::Replay: {
      const Message *message = presenter.card();
      char word[kWordBufferSize] = "";
      const size_t index = presenter.replayIndex(nowMs);
      if (message != nullptr) {
        wordAt(message->text, index, word, sizeof(word));
      }
      screens::replayWord(display, word, index, presenter.replayWordCount());
      return;
    }
    case View::Summary:
      screens::newCount(display, presenter.summaryCount(), "WHILE DO NOT DISTURB WAS ON",
                        link(session, net, nowMs));
      return;
    case View::Burst:
      screens::newCount(display, presenter.burstCount(), "TAP FOR THE LIST", link(session, net, nowMs));
      return;
    case View::Card:
      if (const Message *message = presenter.card()) {
        renderCard(display, session, net, *message, nowMs);
        return;
      }
      break;  // cannot happen; fall back to the idle screen
    case View::Meters:
      screens::meters(display, session.meters, nowMs, link(session, net, nowMs));
      return;
    case View::Idle:
    default:
      break;
  }
  renderIdle(display, session, net, nowMs);
}

}  // namespace lab::pager::views
