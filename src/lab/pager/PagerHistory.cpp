#include "lab/pager/PagerHistory.h"

#include <vector>

#include "lab/hal/WallClock.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/WordPacer.h"
#include "lab/ui/LabUi.h"

namespace lab::pager {

namespace {

// Drawn by the menu in the reader typeface, so sentence case.
constexpr char kRowDnd[] = "Do not disturb: ";
constexpr char kRowAutoStart[] = "Auto-start: ";
constexpr char kOn[] = "On";
constexpr char kOff[] = "Off";
constexpr char kRowClearAll[] = "Clear all";
constexpr char kRowConfirmClear[] = "Tap to clear - swipe to cancel";
constexpr char kRowRelearn[] = "Face-down: learn again";
constexpr char kRowNotLearned[] = "Face-down: lay flat, tap";
constexpr char kRowBack[] = "Back";
constexpr char kUrgentMark[] = "! ";
constexpr char kAgeSeparator[] = " - ";
constexpr size_t kRowWords = 6;

}  // namespace

bool PagerHistory::autoStartOn(Host &host, const char *modeId) {
  return host.prefs().getString(kPrefBootMode, "") == modeId;
}

String PagerHistory::dndRow(const PagerSession &session) const {
  return String(kRowDnd) + (session.presenter.manualDnd() ? kOn : kOff);
}

String PagerHistory::faceDownRow(const PagerSession &session) const {
  return session.flip.calibrated() ? kRowRelearn : kRowNotLearned;
}

String PagerHistory::autoStartRow(Host &host) const {
  return String(kRowAutoStart) + (autoStartOn(host, modeId_) ? kOn : kOff);
}

void PagerHistory::open(Host &host, PagerSession &session, const char *modeId, uint32_t nowMs) {
  modeId_ = modeId;
  std::vector<String> items;
  items.reserve(kHistorySize + 5);
  messageRows_ = 0;
  for (size_t i = 0; i < kHistorySize; ++i) {
    const Message *message = session.queue.newest(i);
    if (message == nullptr) {
      break;
    }
    char words[kRowWords * (kMaxTokenChars + 1)];
    char age[20];
    firstWords(message->text, kRowWords, words, sizeof(words));
    formatMessageAge(*message, nowMs, lab::clock::epochUtc(), age, sizeof(age));
    String row(message->priority == Priority::Urgent ? kUrgentMark : "");
    row += words;
    if (age[0] != '\0') {
      row += kAgeSeparator;
      row += age;
    }
    items.push_back(row);
    ids_[messageRows_++] = message->id;
  }
  items.push_back(dndRow(session));
  items.push_back(autoStartRow(host));
  items.push_back(kRowClearAll);
  items.push_back(faceDownRow(session));
  items.push_back(kRowBack);
  session.presenter.historyOpened();  // everything listed counts as read
  menu_.setItems(std::move(items), 0);
  tracker_.cancel();
  confirming_ = false;
  replayId_ = 0;
  lastTouchMs_ = nowMs;
}

void PagerHistory::cancelConfirm(Host &host) {
  if (confirming_) {
    confirming_ = false;
    menu_.setItem(messageRows_ + 2, kRowClearAll);
    menu_.render(host.display());
  }
}

bool PagerHistory::tick(Host &host, uint32_t nowMs) {
  if (confirming_ && elapsedMs(nowMs, confirmMs_) >= lab::ui::kConfirmTimeoutMs) {
    cancelConfirm(host);
  }
  return elapsedMs(nowMs, lastTouchMs_) >= kHistoryIdleCloseMs;
}

PagerHistory::Result PagerHistory::onTouch(Host &host, PagerSession &session,
                                           const Input::Event &event, uint32_t nowMs) {
  lastTouchMs_ = nowMs;  // any touch keeps the list open...
  session.presenter.noteActivity(nowMs);  // ...and the screen undimmed afterwards
  core::TouchGesture gesture;
  if (event.gesture == Input::Gesture::TouchStart) {
    tracker_.start(event.x, event.y, nowMs);
  } else if (event.gesture == Input::Gesture::TouchMove) {
    tracker_.move(event.x, event.y);
  } else if (Input::isTouchReleaseGesture(event.gesture) && tracker_.active()) {
    gesture = tracker_.release(event.x, event.y, nowMs);
  }
  const ListMenu::Action action = menu_.onTouch(event, nowMs);
  Presenter &presenter = session.presenter;
  if (action == ListMenu::Action::Moved) {
    presenter.feedback(core::Cue::Tick);
    if (confirming_) {
      cancelConfirm(host);  // a swipe cancels "Clear all"
    } else {
      menu_.render(host.display());
    }
    return Result::None;
  }
  if (action != ListMenu::Action::Selected) {
    return Result::None;
  }
  const size_t row = menu_.selected();
  if (row < messageRows_) {
    cancelConfirm(host);
    replayId_ = ids_[row];
    return Result::Replay;
  }
  const size_t option = row - messageRows_;
  if (option == 4) {
    return Result::Close;  // Back
  }
  if (!core::isDeliberateTap(gesture)) {
    return Result::None;  // a resting thumb changes no setting
  }
  switch (option) {
    case 0:
      cancelConfirm(host);
      presenter.setManualDnd(!presenter.manualDnd(), nowMs);
      menu_.setItem(row, dndRow(session));
      presenter.feedback(core::Cue::Confirm);
      break;
    case 1:
      cancelConfirm(host);
      host.setAutoOpenOnBoot(autoStartOn(host, modeId_) ? nullptr : modeId_);
      menu_.setItem(row, autoStartRow(host));  // re-read: shows what was really saved
      presenter.feedback(core::Cue::Confirm);
      break;
    case 3:
      // Forget which way is up (learned wrong, or the board was swapped):
      // the next flat, still stretch after a screen-up tap learns it again.
      cancelConfirm(host);
      if (session.flip.calibrated()) {
        if (host.prefs().putChar(kPrefZSign, 0) == 0) {
          Serial.println("[pager] could not clear pg_zsign; it comes back at the next entry");
        }
        session.flip.reset();
        session.flip.configure(0);
        presenter.setFaceDown(false, nowMs);
        Serial.println("[pager] z sign forgotten; learning again");
        presenter.feedback(core::Cue::Confirm);
      } else {
        presenter.feedback(core::Cue::Tick);
      }
      menu_.setItem(row, faceDownRow(session));
      break;
    case 2:
    default:
      if (!confirming_) {
        confirming_ = true;
        confirmMs_ = nowMs;
        menu_.setItem(row, kRowConfirmClear);
        presenter.feedback(core::Cue::Tick);
        break;
      }
      confirming_ = false;
      presenter.clearAll();
      if (!log::clear()) {
        Serial.println("[pager] clear all: the log files could not be deleted");
      }
      presenter.feedback(core::Cue::Confirm);
      return Result::Close;
  }
  menu_.render(host.display());
  return Result::None;
}

}  // namespace lab::pager
