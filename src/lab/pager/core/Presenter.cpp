#include "lab/pager/core/Presenter.h"

#include <cstdio>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

const char *viewName(View view) {
  switch (view) {
    case View::Idle:
      return "idle";
    case View::Meters:
      return "meters";
    case View::Card:
      return "card";
    case View::Burst:
      return "burst";
    case View::Summary:
      return "summary";
    case View::Replay:
      return "replay";
    case View::Ask:
      return "ask";
    case View::Dark:
      return "dark";
    default:
      return "?";
  }
}

Presenter::Presenter(MessageQueue &queue, MeterBoard &meters, AskState &ask)
    : queue_(queue), meters_(meters), ask_(ask) {}

void Presenter::reset(uint32_t nowMs) {
  limiter_.reset();
  pacer_.stop();
  cueHead_ = 0;
  cueCount_ = 0;
  current_ = 0;
  replaying_ = false;
  replayShown_ = 0;
  burstMode_ = false;
  historyRequested_ = false;
  faceDown_ = false;
  manualDnd_ = false;
  summaryActive_ = false;
  summaryCount_ = 0;
  askFlashActive_ = false;
  lastActivityMs_ = nowMs;
  idleSinceMs_ = nowMs;
  wasIdle_ = false;
  bump();
}

// ---------------------------------------------------------------------------
// Outputs
// ---------------------------------------------------------------------------

View Presenter::view() const {
  if (faceDown_) {
    return View::Dark;
  }
  if (ask_.pending() || askFlashActive_) {
    return View::Ask;
  }
  if (replaying_) {
    return View::Replay;
  }
  if (summaryActive_) {
    return View::Summary;
  }
  if (current_ != 0) {
    return View::Card;
  }
  if (!dnd() && burstMode_ && queue_.pendingCount() > 0) {
    return View::Burst;
  }
  if (meters_.count() > 0) {
    return View::Meters;
  }
  return View::Idle;
}

bool Presenter::takeCue(Cue &out) {
  if (cueCount_ == 0) {
    out = Cue::None;
    return false;
  }
  out = cues_[cueHead_];
  cueHead_ = (cueHead_ + 1) % kCueQueueSize;
  --cueCount_;
  return true;
}

bool Presenter::takeHistoryRequest() {
  const bool requested = historyRequested_;
  historyRequested_ = false;
  return requested;
}

bool Presenter::dimmed(uint32_t nowMs) const {
  return view() == View::Idle && wasIdle_ && elapsedMs(nowMs, lastActivityMs_) >= kIdleDimAfterMs &&
         elapsedMs(nowMs, idleSinceMs_) >= kIdleDimAfterMs;
}

const Message *Presenter::card() const { return queue_.find(current_); }

bool Presenter::cardUrgent() const {
  const Message *message = card();
  return message != nullptr && !replaying_ && message->priority == Priority::Urgent &&
         message->unread;
}

size_t Presenter::burstCount() const { return queue_.pendingCount(); }

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void Presenter::cue(Cue value) {
  if (dnd() || value == Cue::None) {
    return;  // do-not-disturb is silent, whatever the reason for the sound
  }
  if (cueCount_ == kCueQueueSize) {
    return;  // a flood: the sounds already queued say enough
  }
  cues_[(cueHead_ + cueCount_) % kCueQueueSize] = value;
  ++cueCount_;
}

void Presenter::activity(uint32_t nowMs) { lastActivityMs_ = nowMs; }

void Presenter::startReplay(uint32_t nowMs) {
  const Message *message = card();
  if (message == nullptr) {
    return;
  }
  pacer_.start(nowMs, wpm_, countWords(message->text));
  replaying_ = pacer_.active();
  replayShown_ = 0;
  if (!replaying_) {
    current_ = 0;  // nothing to show (cannot happen for a stored message)
  }
}

void Presenter::stopReplay() {
  if (!replaying_) {
    return;
  }
  replaying_ = false;
  pacer_.stop();
  current_ = 0;
}

void Presenter::interruptReplay() {
  if (!replaying_) {
    return;
  }
  // Words nobody could see do not count as read: the message comes back as a
  // card when the screen is free again.
  Message *message = queue_.find(current_);
  if (message != nullptr) {
    message->unread = true;
    message->pending = true;
  }
  stopReplay();
}

void Presenter::releaseCard() {
  Message *message = queue_.find(current_);
  if (message != nullptr && message->unread) {
    message->pending = true;
  }
  current_ = 0;
}

void Presenter::promote(uint32_t nowMs) {
  // In a burst only urgent messages get their own card; the rest are the
  // "N NEW" card.
  Message *next = queue_.nextPending(burstMode_);
  if (next == nullptr) {
    if (burstMode_ && queue_.pendingCount() == 0) {
      burstMode_ = false;
    }
    return;
  }
  next->pending = false;
  current_ = next->id;
  if (next->priority == Priority::Urgent) {
    urgentShownMs_ = nowMs;
    urgentBeepMs_ = nowMs;
    if (!next->alerted) {
      // It arrived during do-not-disturb, so its alert is due now.
      next->alerted = true;
      cue(Cue::Urgent);
    }
  }
  activity(nowMs);
  bump();
}

void Presenter::enterDnd() {
  if (replaying_) {
    // Turning the bar over is itself a pick-up, so the replay being cut short
    // here has usually only just been started by that very movement.
    interruptReplay();
  } else if (current_ != 0) {
    releaseCard();
  }
  summaryActive_ = false;
  ask_.disarmTilt();
  cueHead_ = 0;
  cueCount_ = 0;
}

void Presenter::leaveDnd(uint32_t nowMs) {
  const size_t waiting = queue_.pendingCount();
  if (waiting > 0) {
    summaryActive_ = true;
    summaryStartMs_ = nowMs;
    summaryCount_ = waiting;
    // Many at once: urgent ones still get their own cards, the rest collapse.
    burstMode_ = queue_.pendingCount(Priority::Normal) >= kBurstCount;
  }
  limiter_.reset();
  activity(nowMs);
}

void Presenter::askAnswered(uint32_t nowMs) {
  askFlashActive_ = true;
  askFlashStartMs_ = nowMs;
  cue(Cue::AskAnswered);
  activity(nowMs);
  bump();
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------

uint16_t Presenter::postMessage(Priority priority, const char *title, const char *text,
                                uint32_t nowMs, uint32_t epoch) {
  const uint16_t id = queue_.push(priority, title, text, nowMs, epoch);
  bump();
  if (priority == Priority::Quiet || dnd()) {
    return id;  // history only, or held back until do-not-disturb ends
  }

  const bool urgent = priority == Priority::Urgent;
  const ChimeDecision decision = limiter_.onMessage(urgent, nowMs);
  if (decision.chime) {
    cue(urgent ? Cue::Urgent : Cue::Chime);
  }
  // Its moment to make a sound was now, whether or not the limiter allowed
  // one: only messages held back by do-not-disturb alert later (see promote).
  Message *arrived = queue_.find(id);
  if (arrived != nullptr) {
    arrived->alerted = true;
  }
  if (decision.burst) {
    burstMode_ = true;
  }

  // A card that is merely waiting gives way: to an urgent message, or to the
  // "N NEW" card when a burst starts. A replay in progress is left alone.
  const Message *shown = card();
  if (shown != nullptr && !replaying_ && shown->unread && shown->priority != Priority::Urgent &&
      (urgent || burstMode_)) {
    releaseCard();
  }
  activity(nowMs);
  return id;
}

MeterResult Presenter::updateMeter(const MeterUpdate &update, uint32_t nowMs) {
  const MeterResult result = meters_.update(update, nowMs);
  if (result.outcome == MeterOutcome::Invalid || result.outcome == MeterOutcome::NotFound) {
    return result;
  }
  if (result.event == MeterEvent::Done) {
    cue(Cue::MeterDone);
  } else if (result.event == MeterEvent::Failed) {
    cue(Cue::MeterFailed);
  }
  bump();
  return result;
}

uint16_t Presenter::startAsk(const char *question, const char *optionA, const char *optionB,
                             uint32_t timeoutS, uint32_t nowMs) {
  const uint16_t id = ask_.begin(question, optionA, optionB, timeoutS, nowMs);
  if (id == 0) {
    return 0;
  }
  askFlashActive_ = false;
  // The question covers the screen: a replay in progress comes back as a card
  // once the question is answered.
  interruptReplay();
  cue(Cue::AskPrompt);
  activity(nowMs);
  bump();
  return id;
}

// ---------------------------------------------------------------------------
// The person
// ---------------------------------------------------------------------------

void Presenter::onTap(int x, uint32_t nowMs) {
  const View current = view();
  if (current == View::Dark) {
    return;  // a face-down panel can ghost-tap
  }
  activity(nowMs);
  switch (current) {
    case View::Ask:
      if (ask_.pending() && ask_.answer(x < kAskSplitX ? 0 : 1)) {
        askAnswered(nowMs);
      }
      break;
    case View::Replay:
      stopReplay();
      break;
    case View::Summary:
      summaryActive_ = false;
      break;
    case View::Card: {
      Message *message = queue_.find(current_);
      if (message != nullptr && message->unread) {
        message->unread = false;  // noticed; also ends an urgent alert
        if (!isStaticMessage(message->text)) {
          startReplay(nowMs);
          break;
        }
      }
      current_ = 0;
      break;
    }
    case View::Burst:
      queue_.markAllRead();
      burstMode_ = false;
      historyRequested_ = true;
      break;
    case View::Meters:
      meters_.clearInactive(nowMs);
      break;
    case View::Idle:
    case View::Dark:
    default:
      break;
  }
  bump();
}

void Presenter::onRaise(uint32_t nowMs) {
  if (faceDown_) {
    return;
  }
  activity(nowMs);
  if (view() != View::Card) {
    return;
  }
  Message *message = queue_.find(current_);
  // Short messages are already fully on the card: nothing to replay, and an
  // urgent one stays up until it is tapped.
  if (message == nullptr || !message->unread || isStaticMessage(message->text)) {
    return;
  }
  message->unread = false;
  startReplay(nowMs);
  bump();
}

void Presenter::onTilt(float longAxisG, uint32_t nowMs) {
  if (view() != View::Ask || !ask_.pending()) {
    return;
  }
  if (ask_.feedTilt(longAxisG, nowMs)) {
    askAnswered(nowMs);
  }
}

void Presenter::setFaceDown(bool faceDown, uint32_t nowMs) {
  if (faceDown == faceDown_) {
    return;
  }
  const bool wasDnd = dnd();
  faceDown_ = faceDown;
  if (!wasDnd && dnd()) {
    enterDnd();
  } else if (wasDnd && !dnd()) {
    leaveDnd(nowMs);
  }
  if (!faceDown) {
    cue(Cue::Soft);  // dropped when the menu's do-not-disturb is still on
    activity(nowMs);
  }
  bump();
}

void Presenter::setManualDnd(bool enabled, uint32_t nowMs) {
  if (enabled == manualDnd_) {
    return;
  }
  const bool wasDnd = dnd();
  manualDnd_ = enabled;
  if (!wasDnd && dnd()) {
    enterDnd();
  } else if (wasDnd && !dnd()) {
    leaveDnd(nowMs);
    cue(Cue::Soft);
  }
  activity(nowMs);
  bump();
}

void Presenter::noteActivity(uint32_t nowMs) {
  if (dimmed(nowMs)) {
    bump();
  }
  activity(nowMs);
}

void Presenter::replayFromHistory(uint16_t messageId, uint32_t nowMs) {
  Message *message = queue_.find(messageId);
  if (message == nullptr) {
    return;
  }
  if (replaying_) {
    stopReplay();
  } else if (current_ != 0 && current_ != messageId) {
    releaseCard();
  }
  message->unread = false;
  message->pending = false;
  summaryActive_ = false;
  current_ = messageId;
  if (!isStaticMessage(message->text)) {
    startReplay(nowMs);
  }
  activity(nowMs);
  bump();
}

void Presenter::historyOpened() {
  stopReplay();
  queue_.markAllRead();
  current_ = 0;
  burstMode_ = false;
  summaryActive_ = false;
  bump();
}

void Presenter::clearAll() {
  stopReplay();
  queue_.clear();
  current_ = 0;
  burstMode_ = false;
  summaryActive_ = false;
  bump();
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------

void Presenter::tick(uint32_t nowMs, uint32_t nowEpoch, uint16_t wpm) {
  wpm_ = wpm;

  if (ask_.tick(nowMs)) {
    bump();  // the question expired unanswered
  }
  if (askFlashActive_ && elapsedMs(nowMs, askFlashStartMs_) >= kAskFlashMs) {
    askFlashActive_ = false;
    bump();
  }

  const MeterTick meterTick = meters_.tick(nowMs);
  if (meterTick.changed) {
    bump();
  }
  if (meterTick.stalledLane >= 0) {
    char text[kMaxLabelChars + 16];
    std::snprintf(text, sizeof(text), "%s STALLED",
                  meters_.lane(static_cast<size_t>(meterTick.stalledLane)).label);
    postMessage(Priority::Normal, "METER", text, nowMs, nowEpoch);
  }

  if (replaying_) {
    if (pacer_.done(nowMs)) {
      stopReplay();
      bump();
    } else if (pacer_.index(nowMs) != replayShown_) {
      replayShown_ = pacer_.index(nowMs);
      bump();
    }
  }
  if (summaryActive_ && elapsedMs(nowMs, summaryStartMs_) >= kDndSummaryMs) {
    summaryActive_ = false;
    bump();
  }

  // A stale card id (its message was overwritten by a flood) must not leave
  // the screen on an empty card.
  if (current_ != 0 && queue_.find(current_) == nullptr) {
    replaying_ = false;
    pacer_.stop();
    current_ = 0;
    bump();
  }

  // A card that has already been read (one reopened from the history list)
  // has no claim on the screen: it stays until tapped only while nothing else
  // is waiting. Otherwise it would hold back every later card, urgent or not.
  if (current_ != 0 && !replaying_ && !dnd() && queue_.pendingCount() > 0) {
    const Message *shown = card();
    if (shown != nullptr && !shown->unread) {
      current_ = 0;
      bump();
    }
  }

  const bool askUp = ask_.pending() || askFlashActive_;
  if (!dnd() && !askUp && !replaying_ && !summaryActive_ && current_ == 0) {
    promote(nowMs);
  }

  // Urgent: re-beep once a minute while it is the visible card, for a while.
  if (view() == View::Card && cardUrgent() && elapsedMs(nowMs, urgentShownMs_) < kUrgentMaxMs &&
      elapsedMs(nowMs, urgentBeepMs_) >= kUrgentRebeepMs) {
    urgentBeepMs_ = nowMs;
    cue(Cue::Urgent);
  }

  const bool idle = view() == View::Idle;
  if (idle && !wasIdle_) {
    idleSinceMs_ = nowMs;
  }
  wasIdle_ = idle;
}

}  // namespace lab::pager
