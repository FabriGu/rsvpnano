#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/AskState.h"
#include "lab/pager/core/ChimeLimiter.h"
#include "lab/pager/core/MessageQueue.h"
#include "lab/pager/core/MeterBoard.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/WordPacer.h"

namespace lab::pager {

// What the screen should be showing.
enum class View : uint8_t {
  Idle,     // address, example command, unread count
  Meters,   // one to three progress lanes
  Card,     // one message waiting to be noticed
  Burst,    // "5 NEW": several messages arrived at once
  Summary,  // "3 NEW" for a moment after do-not-disturb ends
  Replay,   // a long message, one word at a time
  Ask,      // a question with two options
  Dark,     // face-down: backlight off
};

const char *viewName(View view);

// A sound to play. The Pager turns these into notes; the logic never touches audio.
enum class Cue : uint8_t {
  None,
  Chime,        // a normal message arrived
  Urgent,       // three rising notes
  Soft,         // do-not-disturb ended
  MeterDone,    // rising arpeggio
  MeterFailed,  // two low notes
  AskPrompt,    // a question appeared
  AskAnswered,
};

// The Pager's behaviour with no hardware in it: what happens to the screen and
// the speaker when messages, meter updates, questions, taps, pick-ups, tilts
// and flips arrive, and as time passes. Everything is driven by the caller's
// clock, so the whole thing runs in a host test.
class Presenter {
 public:
  Presenter(MessageQueue &queue, MeterBoard &meters, AskState &ask);

  // Start of a session: forgets cards, cues and do-not-disturb, keeps the
  // queue, the meters and the question as the caller left them.
  void reset(uint32_t nowMs);

  // --- Things that arrive from the network ---------------------------------
  uint16_t postMessage(Priority priority, const char *title, const char *text, uint32_t nowMs,
                       uint32_t epoch);
  MeterResult updateMeter(const MeterUpdate &update, uint32_t nowMs);
  // Returns the question id, or 0 when one is already pending.
  uint16_t startAsk(const char *question, const char *optionA, const char *optionB,
                    uint32_t timeoutS, uint32_t nowMs);

  // --- Things the person does ----------------------------------------------
  void onTap(int x, uint32_t nowMs);
  void onRaise(uint32_t nowMs);                    // the bar was picked up
  void onTilt(float longAxisG, uint32_t nowMs);    // every motion sample
  void setFaceDown(bool faceDown, uint32_t nowMs);
  void setManualDnd(bool enabled, uint32_t nowMs);
  void noteActivity(uint32_t nowMs);               // any other touch: undim
  void replayFromHistory(uint16_t messageId, uint32_t nowMs);
  void historyOpened();                            // everything counts as read
  void clearAll();

  // --- Time ------------------------------------------------------------------
  // Call every loop. nowEpoch is UTC seconds or 0; wpm is the reader's speed.
  void tick(uint32_t nowMs, uint32_t nowEpoch, uint16_t wpm);

  // --- What to show and play -------------------------------------------------
  View view() const;
  bool takeCue(Cue &cue);
  // True once after a tap on the "N NEW" card: open the history list.
  bool takeHistoryRequest();
  // Changes whenever something visible changed; redraw when it differs.
  uint32_t revision() const { return revision_; }
  // The idle screen has been left alone for kIdleDimAfterMs.
  bool dimmed(uint32_t nowMs) const;

  bool faceDown() const { return faceDown_; }
  bool manualDnd() const { return manualDnd_; }
  bool dnd() const { return faceDown_ || manualDnd_; }

  // Card / Replay: the message on screen (nullptr otherwise).
  const Message *card() const;
  // The card is an unacknowledged urgent one: draw it inverted and pulsing.
  bool cardUrgent() const;
  size_t replayIndex(uint32_t nowMs) const { return pacer_.index(nowMs); }
  size_t replayWordCount() const { return pacer_.wordCount(); }
  size_t burstCount() const;    // Burst: how many messages wait
  size_t summaryCount() const { return summaryCount_; }
  // Ask: the half that was just chosen (0 / 1) while it flashes, else -1.
  int askFlashSide() const { return askFlashActive_ ? ask_.chosen() : -1; }

 private:
  void bump() { ++revision_; }
  void cue(Cue cue);
  void activity(uint32_t nowMs);
  void promote(uint32_t nowMs);
  void startReplay(uint32_t nowMs);
  void stopReplay();
  void interruptReplay();  // stops a replay and puts its message back, unread
  void releaseCard();   // puts an unread card back in the queue
  void enterDnd();
  void leaveDnd(uint32_t nowMs);
  void askAnswered(uint32_t nowMs);

  MessageQueue &queue_;
  MeterBoard &meters_;
  AskState &ask_;
  ChimeLimiter limiter_;
  WordPacer pacer_;

  static constexpr size_t kCueQueueSize = 8;
  Cue cues_[kCueQueueSize] = {};
  size_t cueHead_ = 0;
  size_t cueCount_ = 0;

  uint32_t revision_ = 1;
  uint16_t wpm_ = 300;
  uint32_t lastEpoch_ = 0;

  uint16_t current_ = 0;       // id of the message on the card, 0 = none
  bool replaying_ = false;
  size_t replayShown_ = 0;
  bool burstMode_ = false;
  bool historyRequested_ = false;

  bool faceDown_ = false;
  bool manualDnd_ = false;
  bool summaryActive_ = false;
  uint32_t summaryStartMs_ = 0;
  size_t summaryCount_ = 0;

  uint32_t urgentShownMs_ = 0;
  uint32_t urgentBeepMs_ = 0;

  bool askFlashActive_ = false;
  uint32_t askFlashStartMs_ = 0;

  uint32_t lastActivityMs_ = 0;
  uint32_t idleSinceMs_ = 0;
  bool wasIdle_ = false;
};

}  // namespace lab::pager
