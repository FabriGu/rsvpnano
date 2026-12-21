#include "lab/pager/core/Presenter.h"

#include <cstdio>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerStrings.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

using core::Cue;

const char *viewName(View view) {
  switch (view) {
    case View::Idle:
      return "idle";
    case View::Meters:
      return "meters";
    case View::Card:
      return "card";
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
  faceDown_ = false;
  manualDnd_ = false;
  askFlashActive_ = false;
  askExpiredActive_ = false;
  lastActivityMs_ = nowMs;
  cardTouchMs_ = nowMs;
  bump();
}

// ---------------------------------------------------------------------------
// Outputs
// ---------------------------------------------------------------------------

View Presenter::view() const {
  if (faceDown_) {
    return View::Dark;
  }
  if (ask_.pending() || askFlashActive_ || askExpiredActive_) {
    return View::Ask;
  }
  if (replaying_) {
    return View::Replay;
  }
  if (current_ != 0) {
    return View::Card;
  }
  if (meters_.count() > 0) {
    return View::Meters;
  }
  return View::Idle;
}

bool Presenter::takeCue(Cue &out) {
  if (cueCount_ == 0) {
    return false;
  }
  out = cues_[cueHead_];
  cueHead_ = (cueHead_ + 1) % kCueQueueSize;
  --cueCount_;
  return true;
}

bool Presenter::dimmed(uint32_t nowMs) const {
  const View current = view();
  if (current == View::Ask || current == View::Replay || current == View::Dark) {
    return false;
  }
  if (current == View::Card && cardUrgentPulsing(nowMs)) {
    return false;
  }
  return elapsedMs(nowMs, lastActivityMs_) >= kIdleDimAfterMs;
}

const Message *Presenter::card() const { return queue_.find(current_); }

bool Presenter::cardUrgent() const {
  const Message *message = card();
  return message != nullptr && !replaying_ && message->priority == Priority::Urgent &&
         message->unread;
}

bool Presenter::cardUrgentPulsing(uint32_t nowMs) const {
  return cardUrgent() && elapsedMs(nowMs, urgentShownMs_) < kUrgentMaxMs;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void Presenter::push(Cue value) {
  if (cueCount_ == kCueQueueSize) {
    return;  // a flood: the sounds already queued say enough
  }
  cues_[(cueHead_ + cueCount_) % kCueQueueSize] = value;
  ++cueCount_;
}

void Presenter::cue(Cue value) {
  if (!dnd()) {
    push(value);  // do-not-disturb is silent, whatever the reason for the sound
  }
}

void Presenter::feedback(Cue value) { push(value); }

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

void Presenter::foldNormals() {
  for (size_t i = 0; i < queue_.count(); ++i) {
    Message *message = queue_.newest(i);
    if (message->pending && message->priority == Priority::Normal) {
      message->pending = false;  // still unread: counted in "N NEW"
    }
  }
  const Message *shown = card();
  if (shown != nullptr && !replaying_ && shown->priority == Priority::Normal) {
    current_ = 0;
  }
}

void Presenter::enterDnd() {
  if (replaying_) {
    // Turning the bar over is itself a pick-up, so the replay being cut short
    // here has usually only just been started by that very movement.
    interruptReplay();
  } else if (current_ != 0) {
    releaseCard();
  }
  ask_.disarmTilt();
  cueHead_ = 0;
  cueCount_ = 0;
  push(Cue::Tick);  // the one sound do-not-disturb makes: "heard you"
}

void Presenter::leaveDnd(uint32_t nowMs) {
  const bool waited = queue_.pendingCount() > 0;
  // What waited folds into "N NEW"; urgent messages stay pending, so promote()
  // shows them first.
  foldNormals();
  limiter_.reset();
  activity(nowMs);
  cue(waited ? Cue::Chime : Cue::Tick);
}

void Presenter::askAnswered(uint32_t nowMs) {
  askFlashActive_ = true;
  askFlashStartMs_ = nowMs;
  feedback(Cue::Confirm);
  activity(nowMs);
  bump();
}

void Presenter::postLaneResult(const Lane &lane, MeterEvent event, uint32_t nowMs,
                               uint32_t epoch) {
  char duration[16];
  formatDuration(MeterBoard::elapsedSeconds(lane, nowMs), duration, sizeof(duration));
  char text[kMaxLabelChars + kMaxNoteChars + 24];
  if (event == MeterEvent::Done) {
    std::snprintf(text, sizeof(text), strings::kLaneDoneLine, lane.label, duration);
  } else if (lane.note[0] != '\0') {
    std::snprintf(text, sizeof(text), strings::kLaneFailedNoteLine, lane.label, lane.note);
  } else {
    std::snprintf(text, sizeof(text), strings::kLaneFailedAfterLine, lane.label, duration);
  }
  postMessage(Priority::Quiet, strings::kMeter, text, nowMs, epoch);
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------

uint16_t Presenter::postMessage(Priority priority, const char *title, const char *text,
                                uint32_t nowMs, uint32_t epoch) {
  const uint16_t id = queue_.push(priority, title, text, nowMs, epoch);
  bump();
  activity(nowMs);  // the unread count rose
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
  if (Message *arrived = queue_.find(id)) {
    arrived->alerted = true;
  }
  if (!urgent && decision.burst) {
    foldNormals();  // a burst leaves no card: everything normal is "N NEW"
    return id;
  }

  // A card that is merely waiting gives way to an urgent message; one that
  // has been read (reopened from the list) gives way to anything new. A
  // replay in progress is left alone.
  const Message *shown = card();
  if (shown != nullptr && !replaying_) {
    if (!shown->unread) {
      current_ = 0;
    } else if (urgent && shown->priority != Priority::Urgent) {
      releaseCard();
    }
  }
  return id;
}

MeterResult Presenter::updateMeter(const MeterUpdate &update, uint32_t nowMs, uint32_t epoch) {
  const MeterResult result = meters_.update(update, nowMs);
  if (result.outcome == MeterOutcome::Invalid || result.outcome == MeterOutcome::NotFound) {
    return result;
  }
  bump();
  if (result.outcome == MeterOutcome::Removed || result.lane < 0) {
    return result;
  }
  const Lane &lane = meters_.lane(static_cast<size_t>(result.lane));
  if (result.enteredWaiting) {
    // An agent or a job that needs you. Only worth a sound after it ran a
    // while: one that answers within a minute is being watched anyway.
    if (result.ranMs >= kWaitChimeMinRunMs && limiter_.allowChime(nowMs)) {
      cue(Cue::Chime);
    }
    activity(nowMs);
  }
  if (result.event == MeterEvent::Done || result.event == MeterEvent::Failed) {
    cue(result.event == MeterEvent::Done ? Cue::Success : Cue::Error);
    postLaneResult(lane, result.event, nowMs, epoch);  // also counts as activity
  }
  return result;
}

uint16_t Presenter::startAsk(const char *question, const char *optionA, const char *optionB,
                             uint32_t timeoutS, uint32_t nowMs, bool tiltAnswers) {
  const uint16_t id = ask_.begin(question, optionA, optionB, timeoutS, nowMs, tiltAnswers);
  if (id == 0) {
    return 0;
  }
  askFlashActive_ = false;
  askExpiredActive_ = false;
  // The question covers the screen: a replay in progress comes back as a card
  // once the question is answered.
  interruptReplay();
  cue(Cue::Chime);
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
  touchCard(nowMs);
  switch (current) {
    case View::Ask:
      // During the answer blink and the expired hold a tap does nothing.
      if (ask_.pending() && ask_.answer(x < kAskSplitX ? 0 : 1)) {
        askAnswered(nowMs);
      }
      break;
    case View::Replay:
      stopReplay();
      feedback(Cue::Tick);
      break;
    case View::Card: {
      feedback(Cue::Tick);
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
    case View::Meters:
      // Ticks whether or not anything was finished: the tap was heard.
      meters_.clearInactive(nowMs);
      feedback(Cue::Tick);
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
  if (dimmed(nowMs)) {
    bump();
  }
  activity(nowMs);
  touchCard(nowMs);
  if (view() != View::Card) {
    return;
  }
  Message *message = queue_.find(current_);
  // Messages that fit their card are already all there: nothing to replay,
  // and an urgent one stays up until it is tapped.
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
  const int sideBefore = ask_.tiltSide();
  if (ask_.feedTilt(longAxisG, nowMs)) {
    askAnswered(nowMs);
    return;
  }
  if (ask_.tiltSide() != sideBefore) {
    if (sideBefore < 0) {
      feedback(Cue::Tick);  // a hold started: keep it there
    }
    bump();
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
    activity(nowMs);
    touchCard(nowMs);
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
  }
  activity(nowMs);
  bump();
}

void Presenter::noteActivity(uint32_t nowMs) {
  if (dimmed(nowMs)) {
    bump();
  }
  activity(nowMs);
  touchCard(nowMs);
}

bool Presenter::cancelReplay(uint32_t nowMs) {
  if (!replaying_) {
    return false;
  }
  stopReplay();
  feedback(Cue::Tick);
  activity(nowMs);
  bump();
  return true;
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
  current_ = messageId;
  touchCard(nowMs);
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
  bump();
}

void Presenter::clearAll() {
  stopReplay();
  queue_.clear();
  current_ = 0;
  bump();
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------

void Presenter::expireAsk(uint32_t nowMs) {
  if (ask_.tick(nowMs)) {
    askExpiredActive_ = true;  // the question expired unanswered
    askExpiredStartMs_ = nowMs;
    cue(Cue::Done);
    bump();
  }
  if (askExpiredActive_ && elapsedMs(nowMs, askExpiredStartMs_) >= kAskExpiredMs) {
    askExpiredActive_ = false;
    bump();
  }
  if (askFlashActive_ && elapsedMs(nowMs, askFlashStartMs_) >= kAskFlashMs) {
    askFlashActive_ = false;
    bump();
  }
}

void Presenter::tickMeters(uint32_t nowMs, uint32_t nowEpoch) {
  const MeterTick meterTick = meters_.tick(nowMs);
  if (meterTick.changed) {
    bump();
  }
  if (meterTick.stalledLane >= 0) {
    char text[kMaxLabelChars + 16];
    std::snprintf(text, sizeof(text), strings::kLaneStalledLine,
                  meters_.lane(static_cast<size_t>(meterTick.stalledLane)).label);
    postMessage(Priority::Quiet, strings::kMeter, text, nowMs, nowEpoch);
  }
}

void Presenter::tickReplay(uint32_t nowMs) {
  if (!replaying_) {
    return;
  }
  if (pacer_.done(nowMs)) {
    stopReplay();  // cut back to whatever is underneath
    bump();
  } else if (pacer_.index(nowMs) != replayShown_) {
    replayShown_ = pacer_.index(nowMs);
    bump();
  }
}

void Presenter::foldCard(uint32_t nowMs) {
  if (current_ == 0) {
    return;
  }
  // A card or replay whose message a flood overwrote goes at once, so the
  // screen never sits on nothing; an untouched normal card folds after
  // kCardFoldMs. Urgent cards stay until tapped.
  if (card() == nullptr) {
    stopReplay();
    current_ = 0;
    bump();
  } else if (!replaying_ && !cardUrgent() && elapsedMs(nowMs, cardTouchMs_) >= kCardFoldMs) {
    current_ = 0;
    bump();
  }
}

void Presenter::promote(uint32_t nowMs) {
  const bool askUp = ask_.pending() || askFlashActive_ || askExpiredActive_;
  if (dnd() || askUp || replaying_ || current_ != 0) {
    return;
  }
  Message *next = queue_.nextPending();
  if (next == nullptr) {
    return;
  }
  next->pending = false;
  current_ = next->id;
  touchCard(nowMs);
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

void Presenter::rebeep(uint32_t nowMs) {
  // Urgent: re-beep once a minute while it is the visible card, for a while.
  if (view() == View::Card && cardUrgentPulsing(nowMs) &&
      elapsedMs(nowMs, urgentBeepMs_) >= kUrgentRebeepMs) {
    urgentBeepMs_ = nowMs;
    cue(Cue::Urgent);
  }
}

void Presenter::tick(uint32_t nowMs, uint32_t nowEpoch, uint16_t wpm) {
  wpm_ = wpm;
  expireAsk(nowMs);
  tickMeters(nowMs, nowEpoch);
  tickReplay(nowMs);
  foldCard(nowMs);
  promote(nowMs);
  rebeep(nowMs);
}

}  // namespace lab::pager
