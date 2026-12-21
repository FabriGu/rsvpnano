#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/Cues.h"
#include "lab/pager/core/AskState.h"
#include "lab/pager/core/ChimeLimiter.h"
#include "lab/pager/core/MessageQueue.h"
#include "lab/pager/core/MeterBoard.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/WordPacer.h"

namespace lab::pager {

// What the screen should be showing.
enum class View : uint8_t {
  Idle,    // the hero: "N NEW", the clock, or how to send the first message
  Meters,  // one to five progress lanes
  Card,    // one message waiting to be noticed
  Replay,  // a long message, one word at a time
  Ask,     // a question with two options (and its answer or expiry, briefly)
  Dark,    // face-down: backlight off
};

const char *viewName(View view);

// The Pager's behaviour with no hardware in it: what happens to the screen and
// the speaker when messages, meter updates, questions, taps, pick-ups, tilts
// and flips arrive, and as time passes. Everything is driven by the caller's
// clock, so the whole thing runs in a host test. Sounds are palette cues
// (lab/core/Cues.h); the logic never touches audio.
class Presenter {
 public:
  Presenter(MessageQueue &queue, MeterBoard &meters, AskState &ask);

  // Start of a session: forgets cards, cues and do-not-disturb, keeps the
  // queue, the meters and the question as the caller left them.
  void reset(uint32_t nowMs);

  // --- Things that arrive from the network ---------------------------------
  uint16_t postMessage(Priority priority, const char *title, const char *text, uint32_t nowMs,
                       uint32_t epoch);
  // A lane that finishes also posts a quiet "METER" message (history, log and
  // the unread count; no card), stamped with epoch.
  MeterResult updateMeter(const MeterUpdate &update, uint32_t nowMs, uint32_t epoch);
  // Returns the question id, or 0 when one is already pending.
  uint16_t startAsk(const char *question, const char *optionA, const char *optionB,
                    uint32_t timeoutS, uint32_t nowMs, bool tiltAnswers = true);

  // --- Things the person does ----------------------------------------------
  void onTap(int x, uint32_t nowMs);
  void onRaise(uint32_t nowMs);                    // the bar was picked up
  void onTilt(float longAxisG, uint32_t nowMs);    // every motion sample
  void setFaceDown(bool faceDown, uint32_t nowMs);
  void setManualDnd(bool enabled, uint32_t nowMs);
  void noteActivity(uint32_t nowMs);               // any other touch: undim, keep the card
  // BOOT during a replay: stops it (with a Tick). False when none was running.
  bool cancelReplay(uint32_t nowMs);
  void replayFromHistory(uint16_t messageId, uint32_t nowMs);
  void historyOpened();                            // everything counts as read
  void clearAll();
  // Touch feedback from a screen the Presenter does not own (the list).
  // Plays even in do-not-disturb: it answers a finger, it disturbs no one.
  void feedback(core::Cue cue);

  // --- Time ------------------------------------------------------------------
  // Call every loop. nowEpoch is UTC seconds or 0; wpm is the reader's speed.
  void tick(uint32_t nowMs, uint32_t nowEpoch, uint16_t wpm);

  // --- What to show and play -------------------------------------------------
  View view() const;
  bool takeCue(core::Cue &cue);
  // Changes whenever something visible changed; redraw when it differs.
  uint32_t revision() const { return revision_; }
  // Untouched for kIdleDimAfterMs, on any view but Ask, Replay, Dark and an
  // urgent card that is still pulsing.
  bool dimmed(uint32_t nowMs) const;

  bool faceDown() const { return faceDown_; }
  bool manualDnd() const { return manualDnd_; }
  bool dnd() const { return faceDown_ || manualDnd_; }

  // Card / Replay: the message on screen (nullptr otherwise).
  const Message *card() const;
  // The card is an unacknowledged urgent one.
  bool cardUrgent() const;
  // ...and still inside kUrgentMaxMs: drawn inverted and pulsing. After that
  // it holds steady (and may dim) until tapped.
  bool cardUrgentPulsing(uint32_t nowMs) const;
  size_t replayIndex(uint32_t nowMs) const { return pacer_.index(nowMs); }
  size_t replayWordCount() const { return pacer_.wordCount(); }
  // Ask: the half that was just chosen (0 / 1) while it blinks, else -1.
  int askFlashSide() const { return askFlashActive_ ? ask_.chosen() : -1; }
  // Ask: the question expired; "EXPIRED - NO ANSWER SENT" for kAskExpiredMs.
  bool expiredShowing() const { return askExpiredActive_; }

 private:
  void bump() { ++revision_; }
  void cue(core::Cue cue);   // dropped in do-not-disturb
  void push(core::Cue cue);  // the queue itself
  void activity(uint32_t nowMs) { lastActivityMs_ = nowMs; }
  void touchCard(uint32_t nowMs) { cardTouchMs_ = nowMs; }

  void expireAsk(uint32_t nowMs);
  void tickMeters(uint32_t nowMs, uint32_t nowEpoch);
  void tickReplay(uint32_t nowMs);
  void foldCard(uint32_t nowMs);
  void promote(uint32_t nowMs);
  void rebeep(uint32_t nowMs);

  void startReplay(uint32_t nowMs);
  void stopReplay();
  void interruptReplay();  // stops a replay and puts its message back, unread
  void releaseCard();      // puts an unread card back in the queue
  void foldNormals();      // every waiting normal message, and a normal card, into "N NEW"
  void enterDnd();
  void leaveDnd(uint32_t nowMs);
  void askAnswered(uint32_t nowMs);
  void postLaneResult(const Lane &lane, MeterEvent event, uint32_t nowMs, uint32_t epoch);

  MessageQueue &queue_;
  MeterBoard &meters_;
  AskState &ask_;
  ChimeLimiter limiter_;
  WordPacer pacer_;

  static constexpr size_t kCueQueueSize = 8;
  core::Cue cues_[kCueQueueSize] = {};
  size_t cueHead_ = 0;
  size_t cueCount_ = 0;

  uint32_t revision_ = 1;
  uint16_t wpm_ = 300;

  uint16_t current_ = 0;  // id of the message on the card, 0 = none
  uint32_t cardTouchMs_ = 0;
  bool replaying_ = false;
  size_t replayShown_ = 0;

  bool faceDown_ = false;
  bool manualDnd_ = false;

  uint32_t urgentShownMs_ = 0;
  uint32_t urgentBeepMs_ = 0;

  bool askFlashActive_ = false;
  uint32_t askFlashStartMs_ = 0;
  bool askExpiredActive_ = false;
  uint32_t askExpiredStartMs_ = 0;

  uint32_t lastActivityMs_ = 0;
};

}  // namespace lab::pager
