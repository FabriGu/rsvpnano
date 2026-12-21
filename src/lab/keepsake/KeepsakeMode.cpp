// Lab > Keepsakes: the deck of kept sentences, and the three entry points the
// foundation calls (the deck, the reader capture hook, the Quotes standby face).
//
//   swipe left / right   next / previous card (wraps)
//   swipe up / down      options (KeepsakeOptions)
//   tap                  jump to that sentence in its book; the place left is
//                        stored and "BACK TO MY PLACE" becomes card 1
//   hold 0.8 s           "TAP TO DELETE - SWIPE TO CANCEL"
//   BOOT                 options: back to the deck; deck: Lab list
//
// State and gestures only: drawing is KeepsakeDeckView, the return point
// ReturnPointPrefs. See docs/lab/keepsake.md.
#include "lab/LabModes.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/keepsake/KeepsakeCards.h"
#include "lab/keepsake/KeepsakeCapture.h"
#include "lab/keepsake/KeepsakeDeckView.h"
#include "lab/keepsake/KeepsakeFace.h"
#include "lab/keepsake/KeepsakeOptions.h"
#include "lab/keepsake/KeepsakePrefs.h"
#include "lab/keepsake/KeepsakeStore.h"
#include "lab/keepsake/KeepsakeText.h"
#include "lab/keepsake/ReturnPointPrefs.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

namespace lab {
namespace keepsake {
namespace {

using core::Cue;
static_assert(kNoPosition == kNoSavedPosition, "ReturnPoint.h must match LabMode.h");

constexpr size_t kFirstWordBytes = 96;

class KeepsakeDeck final : public Mode {
 public:
  const char *id() const override { return "keepsake"; }
  const char *label() const override { return "Keepsakes"; }

  void enter(Host &host, uint32_t) override {
    cards_.allocate();
    options_ = confirming_ = leaving_ = holdFired_ = false;
    tracker_.cancel();
    note_.clear();
    cards_.setIndex(0);
    speakerOk_ = sound::begin();
    sensorOk_ = MotionSensor::instance().available() || MotionSensor::instance().begin();
    guard_.screenChanged(millis());
    KeepsakeStore &store = KeepsakeStore::instance();
    status_ = store.load(host.storageReady());
    refresh(host);
    // A keep that failed while the reader was closing had no screen; this is the first.
    const char *unreported = store.takeUnreported();
    if (unreported != nullptr) {
      note_.show(unreported, NoteTone::Accent, ui::kProblemNoteMs);
    } else if (store.keepCount() > 0 && !host.prefs().getBool(kPrefTip, false)) {
      host.prefs().putBool(kPrefTip, true);  // once: App's screensaver pref is not ours to change
      note_.show(text::kTip, NoteTone::Dim, ui::kProblemNoteMs);
    }
  }

  void exit(Host &) override {
    KeepsakeStore::instance().unload();  // nothing is held open; this only drops the offsets
    sound::end();
    tracker_.cancel();
    options_ = confirming_ = leaving_ = false;
    note_.clear();
  }

  void update(Host &host, uint32_t nowMs) override {
    sound::tick(nowMs);
    DisplayManager &d = host.display();
    if (leaving_) return;
    if (options_) {
      optionList_.update(nowMs, d);
      return;
    }
    if (note_.expired(nowMs)) paintFooter(d);
    if (confirming_ && elapsed(nowMs, confirmSinceMs_, ui::kConfirmTimeoutMs)) {
      setConfirming(d, false);  // an unanswered prompt must not wait for a stray tap
    }
    if (!confirming_ && canvasScreen() && tracker_.active() && !holdFired_ && tracker_.stationary()) {
      const uint32_t held = tracker_.heldMs(nowMs);
      if (held >= ui::kHoldMs) {
        holdFired_ = true;
        onHold(d);
      } else if (deletable() && held >= ui::kHoldShowMs && nowMs - lastHoldPaintMs_ >= ui::kFrameMs) {
        lastHoldPaintMs_ = nowMs;  // the meter: footer band only, 30 fps at most
        holdShown_ = true;
        paintFooter(d, static_cast<float>(held - ui::kHoldShowMs) / (ui::kHoldMs - ui::kHoldShowMs));
      }
    }
    if (canvasScreen() && headerStatus(nowMs) != shownStatus_) {
      drawDeckHeader(d, frame(true));  // the two warnings take turns, silently
      d.canvasFlushBand(0, ui::kHeaderBottom);
    }
  }

  void render(Host &host, bool) override {
    DisplayManager &d = host.display();
    if (options_) {
      optionList_.render(d);
      return;
    }
    drawDeck(d, frame(true));
    d.canvasFlush();
  }

  bool onButton(Host &host, const Input::Event &event, uint32_t) override {
    const bool bootTap = Input::hasControl(event.controls, Input::InputPrimary) &&
                         event.gesture == Input::Gesture::ShortPressed;
    if (options_ && bootTap) {
      closeOptions(host);
      return true;
    }
    return false;  // BOOT on the deck: the Lab list
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (leaving_) return;
    if (event.gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
      holdFired_ = holdShown_ = false;
    } else if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
    }
    const bool released = Input::isTouchReleaseGesture(event.gesture) && tracker_.active();
    const core::TouchGesture gesture = released ? tracker_.release(event.x, event.y, nowMs) : core::TouchGesture{};
    if (options_) {
      if (!optionList_.onTouch(host.prefs(), event, released ? &gesture : nullptr, guard_.accepts(nowMs),
                               nowMs, host.display())) {
        closeOptions(host);
      }
      return;
    }
    if (!released) return;
    DisplayManager &d = host.display();
    const bool tap = core::isDeliberateTap(gesture) && guard_.accepts(nowMs);
    if (holdFired_) {
      holdFired_ = false;  // lifting the finger that raised the prompt is not an answer
    } else if (confirming_) {
      if (tap) {
        runConfirmed(host);
      } else if (gesture.isHSwipe || gesture.isVSwipe) {
        setConfirming(d, false);
      }
    } else if (!canvasScreen()) {
      if (tap) {
        host.requestExit();  // fatal: tap or BOOT goes to the Lab list
      }
    } else if (gesture.isHSwipe) {
      step(host, gesture.dx < 0 ? 1 : -1);
    } else if (gesture.isVSwipe) {
      options_ = true;
      optionList_.open(host.prefs());
      repaint(host);
    } else if (tap) {
      onTap(host);
    } else if (holdShown_) {
      paintFooter(d);  // a short hold: take the meter away
    }
  }

 private:
  bool deletable() const { return cards_.kind() == CardKind::Keep || cards_.kind() == CardKind::Return; }
  // A screen with a header and footer (not a fatal or "opening" notice).
  bool canvasScreen() const { return cards_.ready() && !leaving_ && status_ == StoreStatus::Ok; }
  void cue(Cue c) const { playCue(soundOn_, c); }

  // Everything that depends on the card list and the switches.
  void refresh(Host &host) {
    Preferences &prefs = host.prefs();
    captureOn_ = prefs.getBool(kPrefCapture, true);
    knockOn_ = prefs.getBool(kPrefKnock, true);
    soundOn_ = prefs.getBool(kPrefSound, true);
    cards_.reload(prefs);
  }

  // One of a fixed set of strings, compared by pointer: no String per loop.
  const char *headerStatus(uint32_t nowMs) const {
    const bool noSpeaker = soundOn_ && (!speakerOk_ || KeepsakeCapture::speakerMissing());
    if (!sensorOk_ && noSpeaker) return (nowMs / ui::kDegradedRotateMs) % 2 == 0 ? text::kNoSensor : text::kNoSpeaker;
    if (!sensorOk_) return text::kNoSensor;
    if (noSpeaker) return text::kNoSpeaker;
    return captureOn_ ? kNoStatus : text::kCaptureOff;
  }

  // header: the frame will draw the header, so its status is now the one shown.
  DeckFrame frame(bool header = false) {
    DeckFrame f;
    const char *status = headerStatus(millis());
    if (header) shownStatus_ = status;
    f.status = status;
    f.statusUrgent = status != text::kCaptureOff;
    f.card = cards_.index();
    f.count = cards_.count();
    f.note = confirming_ ? String(cards_.kind() == CardKind::Return ? text::kPromptForget : text::kPromptDelete)
                         : note_.text;
    f.noteTone = confirming_ ? NoteTone::Accent : note_.tone;
    f.doomed = confirming_;
    const CardKind kind = cards_.kind();
    if (!cards_.ready()) {
      f.screen = DeckScreen::NoMemory;
    } else if (leaving_) {
      f.screen = DeckScreen::Opening;
    } else if (status_ != StoreStatus::Ok) {
      f.screen = status_ == StoreStatus::NoCard ? DeckScreen::NoCard : DeckScreen::StorageError;
    } else if (kind == CardKind::None) {
      f.screen = DeckScreen::Empty;
      f.knockHint = knockOn_ && captureOn_ && sensorOk_;
    } else if (kind == CardKind::Return) {
      f.screen = DeckScreen::Return;
      f.returnPath = cards_.point().origPath;
      f.returnPercent = cards_.point().origPercent;
    } else {
      f.screen = cards_.recordOk() ? DeckScreen::Card : DeckScreen::Unreadable;
      f.imported = kind == CardKind::Imported;
      f.record = cards_.recordOk() ? &cards_.record() : nullptr;
      f.quote = cards_.text();
    }
    return f;
  }

  void paintFooter(DisplayManager &d, float hold = -1.0f) {
    if (!canvasScreen()) return;  // notices have no footer
    DeckFrame f = frame();
    f.hold = hold;
    drawDeckFooter(d, f);
    d.canvasFlushBand(ui::kFooterTop, ui::kScreenH);
  }
  void repaint(Host &host) {
    guard_.screenChanged(millis());
    render(host, true);
  }
  // A cue and a note, then the footer (or, with `full`, the whole deck) again.
  void say(Host &host, const char *note, NoteTone tone, Cue c, bool full = false) {
    cue(c);
    note_.show(note, tone, tone == NoteTone::Accent ? ui::kProblemNoteMs : ui::kNoteMs);
    full ? repaint(host) : paintFooter(host.display());
  }

  void step(Host &host, int direction) {
    note_.clear();
    cards_.step(direction, host.prefs());
    repaint(host);
  }

  void closeOptions(Host &host) {
    options_ = false;
    refresh(host);
    repaint(host);
  }

  // The hold completed: the doomed card in dim, the prompt in accent. Cancel
  // (a swipe or the timeout) puts it back in ink.
  void setConfirming(DisplayManager &d, bool on) {
    confirming_ = on;
    confirmSinceMs_ = millis();
    note_.clear();
    drawDeck(d, frame(true));
    d.canvasFlush();
    guard_.screenChanged(millis());
  }

  void onHold(DisplayManager &d) {
    if (cards_.kind() == CardKind::Imported) {
      cue(Cue::Refused);  // read-only: it lives in the user's own file
      note_.show(text::kImportedHold, NoteTone::Dim, ui::kNoteMs);
      paintFooter(d);
    } else if (deletable()) {
      setConfirming(d, true);
    }
  }

  void runConfirmed(Host &host) {
    confirming_ = false;
    if (cards_.kind() == CardKind::Return) {
      clearReturnPoint(host.prefs());
      refresh(host);
      return say(host, text::kForgotten, NoteTone::Ink, Cue::Confirm, true);
    }
    KeepsakeStore &store = KeepsakeStore::instance();
    const StoreStatus status = store.remove(cards_.storeIndex());  // reloads the card list
    refresh(host);  // the next card takes this one's place
    if (status != StoreStatus::Ok) {
      say(host, status == StoreStatus::NoCard ? ui::kNoSdCard : text::kDeleteFailed, NoteTone::Accent,
          Cue::Error, true);
    } else if (store.exportFailed()) {
      say(host, text::kExportStale, NoteTone::Accent, Cue::Confirm, true);
    } else {
      say(host, text::kDeleted, NoteTone::Ink, Cue::Confirm, true);
    }
  }

  void onTap(Host &host) {
    switch (cards_.kind()) {
      case CardKind::Return: return returnToPlace(host);
      case CardKind::Keep: return jumpToKeep(host);
      case CardKind::Imported: return say(host, text::kImportedTap, NoteTone::Dim, Cue::Refused);
      case CardKind::None: return;
    }
  }

  // "OPENING BOOK" while a book loads into the reader; the App closes the deck
  // on its next loop. False (the deck is back) when it did not open.
  bool open(Host &host, const char *path, uint32_t index, const char *firstWord, OpenResult &result) {
    if (!leaving_) {
      leaving_ = true;
      render(host, true);
    }
    result = host.openBookAt(path, index, firstWord, false);
    leaving_ = result == OpenResult::Ok;
    return leaving_;
  }

  void jumpToKeep(Host &host) {
    const KeepRecord &keep = cards_.record();
    if (!cards_.recordOk()) return cue(Cue::Refused);  // the card itself says it cannot be read
    if (!host.storageReady()) return say(host, ui::kNoSdCard, NoteTone::Accent, Cue::Refused);
    if (keep.bookPath[0] == '\0') return say(host, text::kNoBook, NoteTone::Accent, Cue::Refused);
    char firstWord[kFirstWordBytes];
    firstQuoteWord(keep.text, firstWord, sizeof(firstWord));
    // point() keeps the old way back, to put back if the jump goes nowhere.
    bool stored = false;
    if (!storeJumpPoint(host, keep, cards_.nextPoint(), stored)) {
      return say(host, text::kPointNotSaved, NoteTone::Accent, Cue::Error);
    }
    OpenResult result;
    if (open(host, keep.bookPath, keep.wordIndex, firstWord, result)) return;
    if (stored && cards_.hasReturn()) {
      saveReturnPoint(host.prefs(), cards_.point());  // NOTHING MOVED, the way back included
    } else if (stored) {
      clearReturnPoint(host.prefs());
    }
    refresh(host);
    say(host, result == OpenResult::BookNotFound ? text::kJumpGone : text::kJumpChanged, NoteTone::Accent,
        Cue::Error, true);
  }

  void returnToPlace(Host &host) {
    if (!host.storageReady()) return say(host, ui::kNoSdCard, NoteTone::Accent, Cue::Refused);
    const ReturnPoint &point = cards_.point();
    leaving_ = true;
    render(host, true);  // "OPENING BOOK" from the start: the first open can take a while
    // The other book gets its old place back only if the reader has not read on in it.
    if (returnRestoresDest(point, host.savedPositionFor(point.destPath)) &&
        host.openBookAt(point.destPath, returnDestIndex(point), "", true) != OpenResult::Ok) {
      Serial.printf("[keepsake] could not put back the place in %s\n", point.destPath);
    }
    OpenResult result;
    if (open(host, point.origPath, point.origIndex, "", result)) return clearReturnPoint(host.prefs());
    // The point is kept: hold the card to forget it.
    say(host, result == OpenResult::BookNotFound ? text::kReturnGone : text::kReturnChanged,
        NoteTone::Accent, Cue::Error, true);
  }

  KeepsakeCards cards_;
  KeepsakeOptions optionList_;
  core::TouchTracker tracker_;
  core::TapGuard guard_;
  FooterNote note_;
  static constexpr const char *kNoStatus = "";  // the battery label
  const char *shownStatus_ = kNoStatus;
  StoreStatus status_ = StoreStatus::Ok;
  uint32_t confirmSinceMs_ = 0;
  uint32_t lastHoldPaintMs_ = 0;
  bool options_ = false;
  bool confirming_ = false;
  bool holdFired_ = false;
  bool holdShown_ = false;
  bool leaving_ = false;
  bool sensorOk_ = false;
  bool speakerOk_ = false;
  bool captureOn_ = true;
  bool knockOn_ = true;
  bool soundOn_ = true;
};

}  // namespace
}  // namespace keepsake

Mode &keepsakeMode() {
  static keepsake::KeepsakeDeck deck;
  return deck;
}

ReaderHook &keepsakeReaderHook() {
  static keepsake::KeepsakeCapture capture;
  return capture;
}

StandbyFace &keepsakeStandbyFace() {
  static keepsake::KeepsakeFace face;
  return face;
}

}  // namespace lab
