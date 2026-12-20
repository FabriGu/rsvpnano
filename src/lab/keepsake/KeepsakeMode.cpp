// Lab > Keepsakes: the deck of kept sentences, and the three entry points the
// foundation calls (the deck, the reader capture hook, the Quotes standby face).
//
//   swipe left / right   next / previous card
//   swipe up / down      options (Shake to keep, Knock to keep, Keep sound)
//   tap                  jump to that sentence in its book (a return point is
//                        stored first; "RETURN TO MY PLACE" becomes card 1 and
//                        never overwrites a place newer than the jump)
//   hold 0.8 s           "TAP TO DELETE - SWIPE TO CANCEL"
//   BOOT / PWR           Lab list / main menu (framework defaults)
//
// See docs/lab/keepsake.md.
#include <cstring>

#include "display/DisplayManager.h"
#include "lab/LabListMenu.h"
#include "lab/LabModes.h"
#include "lab/core/ClockMath.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/keepsake/KeepsakeAlloc.h"
#include "lab/keepsake/KeepsakeCapture.h"
#include "lab/keepsake/KeepsakeDraw.h"
#include "lab/keepsake/KeepsakeFace.h"
#include "lab/keepsake/KeepsakePrefs.h"
#include "lab/keepsake/KeepsakeStore.h"
#include "lab/keepsake/core/Elapsed.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/ReturnPoint.h"
#include "text/TextNormalizer.h"

namespace lab {
namespace keepsake {
namespace {

static_assert(kNoPosition == kNoSavedPosition, "ReturnPoint.h must match LabMode.h");

constexpr int kMarginX = 12;
constexpr int kFooterY = 154;        // 14 px of text, 4 px above the bottom edge
constexpr int kFooterGapPx = 18;     // between the left and right footer labels
constexpr int kCardAreaTop = 4;
constexpr int kCardAreaBottom = 148;
constexpr int kTitleScale = 3;
constexpr int kTitleY = 46;
constexpr int kSubtitleY = 92;
constexpr int kHintY = 118;
constexpr int kFooterMinHeadChars = 12;  // below this the date is dropped first
constexpr size_t kFirstWordBytes = 96;
constexpr size_t kDateBytes = 24;

constexpr char kMsgNoCard[] = "NO SD CARD";
constexpr char kMsgNoMemory[] = "OUT OF MEMORY";
constexpr char kMsgBookNotFound[] = "BOOK NOT FOUND - NOTHING MOVED";
constexpr char kMsgBookChanged[] = "BOOK CHANGED - NOTHING MOVED";
constexpr char kMsgNoBook[] = "NO BOOK STORED WITH THIS KEEP";
constexpr char kMsgImportedTap[] = "IMPORTED QUOTE - NO BOOK TO OPEN";
constexpr char kMsgImportedHold[] = "IMPORTED QUOTE - EDIT QUOTES.TXT";
constexpr char kMsgUnreadable[] = "THIS KEEP CANNOT BE READ";
constexpr char kMsgPointNotSaved[] = "RETURN POINT NOT SAVED - NOT OPENED";
constexpr char kMsgDeleteFailed[] = "DELETE FAILED - SD CARD ERROR";
constexpr char kMsgExportStale[] = "DELETED - MARKDOWN FILE NOT UPDATED";
constexpr char kMsgReturnGone[] = "BOOK NOT FOUND - RETURN POINT CLEARED";
constexpr char kMsgReturnChanged[] = "BOOK CHANGED - RETURN POINT CLEARED";
constexpr char kPromptDelete[] = "TAP TO DELETE - SWIPE TO CANCEL";
constexpr char kPromptForget[] = "TAP TO FORGET - SWIPE TO CANCEL";
constexpr char kPromptReturn[] = "YOU READ ON - TAP TO GO BACK ANYWAY";

enum class View : uint8_t { Deck, Options, Confirm };
enum class CardKind : uint8_t { None, Return, Keep, Imported };
enum class ConfirmAction : uint8_t { DeleteKeep, ForgetReturn, Return };
enum OptionRow : size_t { OptionShake, OptionKnock, OptionSound, OptionBack, OptionCount };

// --- Return point in preferences ----------------------------------------------

void loadReturnPoint(Preferences &prefs, ReturnPoint &point) {
  point = ReturnPoint{};
  if (!prefs.isKey(kPrefOrigPath)) {
    return;
  }
  const String orig = prefs.getString(kPrefOrigPath, "");
  if (orig.isEmpty() || orig.length() >= sizeof(point.origPath)) {
    Serial.println("[keepsake] stored return point is unusable; ignoring it");
    return;
  }
  strlcpy(point.origPath, orig.c_str(), sizeof(point.origPath));
  point.origIndex = prefs.getUInt(kPrefOrigIndex, 0);
  if (prefs.isKey(kPrefDestPath)) {
    const String dest = prefs.getString(kPrefDestPath, "");
    if (dest.length() < sizeof(point.destPath)) {
      strlcpy(point.destPath, dest.c_str(), sizeof(point.destPath));
    }
  }
  point.destIndex = prefs.isKey(kPrefDestIndex) ? prefs.getUInt(kPrefDestIndex, kNoPosition) : kNoPosition;
  // Missing: nothing is known about where the jump landed, so returning will
  // not put any old place back over a newer one.
  point.jumpIndex = prefs.isKey(kPrefJumpIndex) ? prefs.getUInt(kPrefJumpIndex, kNoPosition) : kNoPosition;
  point.valid = true;
}

void clearReturnPoint(Preferences &prefs) {
  for (const char *key : {kPrefOrigPath, kPrefOrigIndex, kPrefDestPath, kPrefDestIndex, kPrefJumpIndex}) {
    if (prefs.isKey(key) && !prefs.remove(key)) {
      Serial.printf("[keepsake] could not clear %s\n", key);
    }
  }
}

bool saveReturnPoint(Preferences &prefs, const ReturnPoint &point) {
  if (!point.valid || point.origPath[0] == '\0') {
    clearReturnPoint(prefs);
    return true;
  }
  bool ok = prefs.putString(kPrefOrigPath, point.origPath) > 0 &&
            prefs.putUInt(kPrefOrigIndex, point.origIndex) > 0 &&
            prefs.putUInt(kPrefJumpIndex, point.jumpIndex) > 0;
  if (point.destPath[0] != '\0') {
    ok = ok && prefs.putString(kPrefDestPath, point.destPath) > 0 &&
         prefs.putUInt(kPrefDestIndex, point.destIndex) > 0;
  } else {
    for (const char *key : {kPrefDestPath, kPrefDestIndex}) {
      if (prefs.isKey(key)) {
        prefs.remove(key);
      }
    }
  }
  if (!ok) {
    Serial.println("[keepsake] could not store the return point");
  }
  return ok;
}

// "/books/books/Some Book.rsvp" -> "Some Book", in the encoding the fonts draw
// (a file name is UTF-8; the library list converts it the same way).
String bookNameFromPath(const char *path) {
  String name(path);
  const int slash = name.lastIndexOf('/');
  if (slash >= 0) {
    name = name.substring(slash + 1);
  }
  const int dot = name.lastIndexOf('.');
  if (dot > 0) {
    name = name.substring(0, dot);
  }
  return RsvpText::normalizeDisplayText(name);
}

// --- The deck -------------------------------------------------------------------

class KeepsakeDeck final : public Mode {
 public:
  const char *id() const override { return "keepsake"; }
  const char *label() const override { return "Keepsakes"; }
  // keepAwake() stays false: the deck is read, not waved, and idles into standby.

  void enter(Host &host, uint32_t) override {
    if (buffers_ == nullptr) {
      buffers_ = allocateBuffers<Buffers>("the keepsake deck");
    }
    view_ = View::Deck;
    tracker_.cancel();
    holdFired_ = false;
    leaving_ = false;
    message_ = "";
    card_ = 0;
    reload(host);
    // A keep that failed to save while the reader was closing had no screen to
    // say so on. This is the first one that can.
    const char *unreported = KeepsakeStore::instance().takeUnreported();
    if (unreported != nullptr) {
      showMessage(host, unreported);
    }
  }

  void exit(Host &) override {
    // Nothing is held open between calls; this only drops the offsets.
    KeepsakeStore::instance().unload();
    tracker_.cancel();
    view_ = View::Deck;
    message_ = "";
    leaving_ = false;
  }

  void update(Host &host, uint32_t nowMs) override {
    if (leaving_) {
      return;
    }
    // elapsed(), not a plain subtraction: both stamps are taken with millis()
    // during a touch, which is later than this loop's nowMs. Subtracting would
    // wrap and wipe a message in the same loop that raised it.
    if (!message_.isEmpty() && elapsed(nowMs, messageSinceMs_, kCardMessageMs)) {
      message_ = "";
      if (view_ != View::Options) {
        render(host, true);
      }
    }
    if (view_ == View::Confirm && elapsed(nowMs, confirmSinceMs_, kConfirmTimeoutMs)) {
      view_ = View::Deck;  // an unanswered delete prompt must not wait for a stray tap
      render(host, true);
    }
    if (view_ == View::Deck && tracker_.active() && !holdFired_ && tracker_.stationary() &&
        tracker_.heldMs(nowMs) >= kDeleteHoldMs) {
      holdFired_ = true;
      onHold(host, nowMs);
    }
  }

  void render(Host &host, bool) override {
    if (view_ == View::Options) {
      menu_.render(host.display());
      return;
    }
    renderDeck(host);
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (leaving_) {
      return;
    }
    if (view_ == View::Options) {
      onOptionsTouch(host, event, nowMs);
      return;
    }
    if (event.gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
      holdFired_ = false;
      return;
    }
    if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
      return;
    }
    if (!Input::isTouchReleaseGesture(event.gesture) || !tracker_.active()) {
      return;
    }
    const core::TouchGesture gesture = tracker_.release(event.x, event.y, nowMs);
    if (holdFired_) {
      holdFired_ = false;  // lifting the finger that raised the prompt is not an answer
      return;
    }

    if (view_ == View::Confirm) {
      if (core::isDeliberateTap(gesture)) {
        runConfirmed(host);
      } else if (gesture.isHSwipe || gesture.isVSwipe) {
        view_ = View::Deck;
        render(host, true);
      }
      return;
    }

    message_ = "";
    if (gesture.isHSwipe) {
      step(host, gesture.dx < 0 ? 1 : -1);
    } else if (gesture.isVSwipe) {
      openOptions(host);
    } else if (core::isDeliberateTap(gesture)) {
      onTap(host);
    } else {
      render(host, true);  // clears a dismissed message
    }
  }

 private:
  // In PSRAM (KeepsakeAlloc.h).
  struct Buffers {
    KeepRecord record;             // the card on screen
    char cardText[kMaxTextBytes];  // its text cut to kCardMaxWords
    ReturnPoint point;             // as stored in preferences
    ReturnPoint updated;           // what a jump is about to store
  };

  // --- Cards -------------------------------------------------------------------

  size_t cardCount() const {
    return (hasReturn_ ? 1 : 0) + KeepsakeStore::instance().count();
  }
  size_t storeIndex() const { return card_ - (hasReturn_ ? 1 : 0); }

  CardKind kind() const {
    if (cardCount() == 0) {
      return CardKind::None;
    }
    if (hasReturn_ && card_ == 0) {
      return CardKind::Return;
    }
    return KeepsakeStore::instance().isImported(storeIndex()) ? CardKind::Imported : CardKind::Keep;
  }

  void reload(Host &host) {
    status_ = KeepsakeStore::instance().load(host.storageReady());
    refresh(host);
  }

  // Everything that depends on the card list, without reading the card again.
  void refresh(Host &host) {
    sensorOk_ = MotionSensor::instance().available();
    captureOn_ = host.prefs().getBool(kPrefCapture, true);
    hasReturn_ = false;
    returnIndex_ = 0;
    if (buffers_ != nullptr) {
      ReturnPoint &point = buffers_->point;
      loadReturnPoint(host.prefs(), point);
      hasReturn_ = point.valid;
      if (hasReturn_) {
        // The word the card names is the one a tap would open.
        const ReturnPlan plan = currentReturnPlan(host);
        returnIndex_ = plan.count > 0 ? plan.steps[plan.count - 1].index : point.origIndex;
      }
    }
    const size_t count = cardCount();
    if (card_ >= count) {
      card_ = count == 0 ? 0 : count - 1;
    }
    loadCard();
  }

  void loadCard() {
    recordOk_ = false;
    const CardKind cardKind = kind();
    if (buffers_ == nullptr || (cardKind != CardKind::Keep && cardKind != CardKind::Imported)) {
      return;
    }
    recordOk_ = KeepsakeStore::instance().read(storeIndex(), buffers_->record);
    if (recordOk_) {
      limitWords(buffers_->record.text, kCardMaxWords, buffers_->cardText, sizeof(buffers_->cardText));
    }
  }

  void step(Host &host, int direction) {
    const size_t count = cardCount();
    if (count > 1) {
      card_ = (card_ + count + (direction > 0 ? 1 : count - 1)) % count;
      loadCard();
    }
    render(host, true);
  }

  void showMessage(Host &host, const char *text) {
    message_ = text;
    messageSinceMs_ = millis();  // not the loop's nowMs: opening a book can block for seconds
    Serial.printf("[keepsake] %s\n", text);
    if (view_ != View::Options) {
      render(host, true);
    }
  }

  // --- Gestures ------------------------------------------------------------------

  void onHold(Host &host, uint32_t nowMs) {
    switch (kind()) {
      case CardKind::Keep:
        confirmAction_ = ConfirmAction::DeleteKeep;
        break;
      case CardKind::Return:
        confirmAction_ = ConfirmAction::ForgetReturn;
        break;
      case CardKind::Imported:
        showMessage(host, kMsgImportedHold);  // read-only: it lives in the user's own file
        return;
      case CardKind::None:
        return;
    }
    view_ = View::Confirm;
    confirmSinceMs_ = nowMs;
    message_ = "";
    render(host, true);
  }

  void runConfirmed(Host &host) {
    view_ = View::Deck;
    if (confirmAction_ == ConfirmAction::Return) {
      if (kind() == CardKind::Return) {
        returnToPlace(host);
      } else {
        render(host, true);
      }
      return;
    }
    if (confirmAction_ == ConfirmAction::ForgetReturn) {
      clearReturnPoint(host.prefs());
      refresh(host);
      render(host, true);
      return;
    }
    if (kind() != CardKind::Keep) {
      render(host, true);
      return;
    }
    KeepsakeStore &store = KeepsakeStore::instance();
    const StoreStatus status = store.remove(storeIndex());  // reloads the card list
    const bool exportStale = status == StoreStatus::Ok && store.exportFailed();
    refresh(host);
    if (status == StoreStatus::NoCard) {
      showMessage(host, kMsgNoCard);
    } else if (status != StoreStatus::Ok) {
      showMessage(host, kMsgDeleteFailed);
    } else if (exportStale) {
      showMessage(host, kMsgExportStale);
    } else {
      render(host, true);
    }
  }

  void onTap(Host &host) {
    switch (kind()) {
      case CardKind::Return:
        if (buffers_ != nullptr &&
            returnNeedsConfirm(buffers_->point, host.savedPositionFor(returnDestPath(buffers_->point)))) {
          // Same book, and the reader has read on from where the jump landed:
          // going back gives up the newer place, so one more tap is asked for.
          confirmAction_ = ConfirmAction::Return;
          view_ = View::Confirm;
          confirmSinceMs_ = millis();
          render(host, true);
          return;
        }
        returnToPlace(host);
        return;
      case CardKind::Keep:
        jumpToKeep(host);
        return;
      case CardKind::Imported:
        showMessage(host, kMsgImportedTap);
        return;
      case CardKind::None:
        render(host, true);
        return;
    }
  }

  // --- Jump and return -------------------------------------------------------------

  void jumpToKeep(Host &host) {
    if (buffers_ == nullptr) {
      showMessage(host, kMsgNoMemory);
      return;
    }
    if (!recordOk_) {
      showMessage(host, kMsgUnreadable);
      return;
    }
    if (!host.storageReady()) {
      showMessage(host, kMsgNoCard);
      return;
    }
    const KeepRecord &record = buffers_->record;
    if (record.bookPath[0] == '\0') {
      showMessage(host, kMsgNoBook);
      return;
    }

    char firstWord[kFirstWordBytes];
    firstQuoteWord(record.text, firstWord, sizeof(firstWord));

    String currentPath;
    uint32_t currentIndex = 0;
    const bool haveCurrent = host.currentPosition(currentPath, currentIndex) &&
                             currentPath.length() < sizeof(buffers_->point.origPath);
    const ReturnPoint &stored = buffers_->point;
    // Every saved place is read before anything moves.
    JumpInput jump;
    jump.haveCurrent = haveCurrent;
    jump.currentPath = currentPath.c_str();
    jump.currentIndex = currentIndex;
    jump.destPath = record.bookPath;
    jump.jumpIndex = record.wordIndex;
    jump.destSaved = host.savedPositionFor(record.bookPath);
    jump.oldDestSaved = stored.valid ? host.savedPositionFor(returnDestPath(stored)) : kNoPosition;
    ReturnPoint &updated = buffers_->updated;
    const JumpPlan plan = planJump(stored, jump, updated);

    bool restoredOldDestination = false;
    if (plan.restoreOldDestination) {
      // Only one destination is remembered, so the previous jump's book gets
      // its old place back now (planJump: only if it is still where that jump
      // left it).
      const char *oldDest = returnDestPath(stored);
      if (host.openBookAt(oldDest, returnDestIndex(stored), "", true) == OpenResult::Ok) {
        restoredOldDestination = true;
      } else {
        Serial.printf("[keepsake] could not put back the place in %s\n", oldDest);
      }
    }

    OpenResult result = OpenResult::Ok;
    const bool pointSaved = !plan.pointChanged || saveReturnPoint(host.prefs(), updated);
    if (pointSaved) {
      result = host.openBookAt(record.bookPath, record.wordIndex, firstWord, false);
      if (result == OpenResult::Ok) {
        buffers_->point = updated;
        leaving_ = true;  // the App closes the deck on its next loop
        return;
      }
    }

    // Nothing moved: the stored return point goes back to what it was, and if
    // restoring the old destination moved the open book, so does that.
    if (plan.pointChanged) {
      saveReturnPoint(host.prefs(), stored);  // best effort
    }
    if (restoredOldDestination && haveCurrent &&
        host.openBookAt(currentPath, currentIndex, "", true) != OpenResult::Ok) {
      Serial.printf("[keepsake] could not reopen %s\n", currentPath.c_str());
    }
    refresh(host);
    if (!pointSaved) {
      showMessage(host, kMsgPointNotSaved);
    } else {
      showMessage(host, result == OpenResult::BookNotFound ? kMsgBookNotFound : kMsgBookChanged);
    }
  }

  // What a tap on the return card would do right now, from where each book is.
  ReturnPlan currentReturnPlan(Host &host) {
    const ReturnPoint &point = buffers_->point;
    return planReturn(point, host.savedPositionFor(point.origPath),
                      host.savedPositionFor(returnDestPath(point)));
  }

  void returnToPlace(Host &host) {
    if (buffers_ == nullptr) {
      showMessage(host, kMsgNoMemory);
      return;
    }
    if (!host.storageReady()) {
      showMessage(host, kMsgNoCard);  // the point is kept for when the card is back
      return;
    }
    // planReturn leaves a book alone when the reader has read on in it since
    // the jump: an old place is never put back over a newer one.
    const ReturnPlan plan = currentReturnPlan(host);
    OpenResult result = OpenResult::BookNotFound;
    for (size_t i = 0; i < plan.count; ++i) {
      const ReturnStep &step = plan.steps[i];
      result = host.openBookAt(step.path, step.index, "", step.stayInLab);
      if (step.stayInLab && result != OpenResult::Ok) {
        // The other book's old place could not be put back. Still go home.
        Serial.printf("[keepsake] could not put back the place in %s\n", step.path);
      }
    }
    // Either way the point is spent: a book that is gone cannot be returned to.
    clearReturnPoint(host.prefs());
    if (result == OpenResult::Ok) {
      buffers_->point = ReturnPoint{};
      leaving_ = true;
      return;
    }
    refresh(host);
    showMessage(host, result == OpenResult::BookNotFound ? kMsgReturnGone : kMsgReturnChanged);
  }

  // --- Options ---------------------------------------------------------------------

  String optionLabel(Host &host, size_t row) const {
    Preferences &prefs = host.prefs();
    const bool captureOn = prefs.getBool(kPrefCapture, true);
    String label;
    switch (row) {
      case OptionShake:
        label = String("Shake to keep: ") + (captureOn ? "On" : "Off");
        if (!sensorOk_) {
          label += " (no motion sensor)";
        }
        break;
      case OptionKnock:
        label = String("Knock to keep: ") + (prefs.getBool(kPrefKnock, true) ? "On" : "Off");
        if (!sensorOk_) {
          label += " (no motion sensor)";
        } else if (!captureOn && prefs.getBool(kPrefKnock, true)) {
          label += " (needs Shake to keep)";  // ks_on is the master switch
        }
        break;
      case OptionSound:
        label = String("Keep sound: ") + (prefs.getBool(kPrefSound, true) ? "On" : "Off");
        break;
      default:
        return String("Back");
    }
    if (row == unsavedRow_) {
      label += " - NOT SAVED";
    }
    return label;
  }

  void openOptions(Host &host) {
    view_ = View::Options;
    unsavedRow_ = OptionCount;
    std::vector<String> items;
    items.reserve(OptionCount);
    for (size_t row = 0; row < OptionCount; ++row) {
      items.push_back(optionLabel(host, row));
    }
    menu_.setItems(std::move(items), 0);
    menu_.render(host.display());
  }

  void toggleOption(Host &host, size_t row, const char *key) {
    const bool next = !host.prefs().getBool(key, true);
    unsavedRow_ = OptionCount;
    if (host.prefs().putBool(key, next) == 0) {
      Serial.printf("[keepsake] could not save %s\n", key);
      unsavedRow_ = row;
    }
    for (size_t i = 0; i < OptionCount; ++i) {
      menu_.setItem(i, optionLabel(host, i));
    }
    menu_.render(host.display());
  }

  void onOptionsTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
    const ListMenu::Action action = menu_.onTouch(event, nowMs);
    if (action == ListMenu::Action::Moved) {
      menu_.render(host.display());
      return;
    }
    if (action != ListMenu::Action::Selected) {
      return;
    }
    switch (menu_.selected()) {
      case OptionShake:
        toggleOption(host, OptionShake, kPrefCapture);
        return;
      case OptionKnock:
        toggleOption(host, OptionKnock, kPrefKnock);
        return;
      case OptionSound:
        toggleOption(host, OptionSound, kPrefSound);
        return;
      default:
        view_ = View::Deck;
        tracker_.cancel();
        captureOn_ = host.prefs().getBool(kPrefCapture, true);
        render(host, true);
        return;
    }
  }

  // --- Drawing ---------------------------------------------------------------------

  void drawCentered(DisplayManager &display, const char *text, int y, uint16_t color, int scale) {
    display.canvasTinyTextCentered(fitTiny(text, display.canvasWidth() - 2 * kMarginX, scale), y, color,
                                   scale);
  }

  void renderEmpty(Host &host) {
    DisplayManager &display = host.display();
    const uint16_t word = display.themeWord();
    const uint16_t dim = display.themeDim();
    const uint16_t focus = display.themeFocus();
    if (status_ == StoreStatus::NoCard) {
      drawCentered(display, kMsgNoCard, kTitleY, focus, kTitleScale);
      drawCentered(display, "KEEPSAKES ARE STORED ON THE CARD", kSubtitleY, dim, kTinyScale);
    } else if (status_ != StoreStatus::Ok) {
      drawCentered(display, "SD CARD ERROR", kTitleY, focus, kTitleScale);
      drawCentered(display, "COULD NOT READ /KEEPSAKES/INDEX.TSV", kSubtitleY, dim, kTinyScale);
    } else {
      drawCentered(display, "SHAKE WHILE READING TO KEEP A SENTENCE", kTitleY + 8, word, kTinyScale);
      if (!sensorOk_) {
        drawCentered(display, "NO MOTION SENSOR FOUND - CAPTURE IS OFF", kSubtitleY, focus, kTinyScale);
      } else if (!captureOn_) {
        drawCentered(display, "SHAKE TO KEEP IS OFF - SEE OPTIONS", kSubtitleY, focus, kTinyScale);
      } else {
        drawCentered(display, "ON A STAND: KNOCK TWICE", kSubtitleY, dim, kTinyScale);
      }
    }
    drawCentered(display, "SWIPE UP OR DOWN FOR OPTIONS", kHintY, dim, kTinyScale);
  }

  // "TITLE - CHAPTER - 43% - 2026-12-20", shortened from the title end first,
  // then by dropping the date.
  String keepFooter(const KeepRecord &record, int maxWidthPx) const {
    const int advance = kTinyAdvancePx * kTinyScale;
    const int maxChars = (maxWidthPx + kTinyScale) / advance;
    String tail = String(" - ") + String(static_cast<unsigned>(record.percent)) + "%";
    String date;
    if (record.epoch >= core::kClockMinValidEpoch) {
      char formatted[kDateBytes];
      if (core::formatLocal(record.epoch, clock::tzOffsetMinutes(), false, formatted, sizeof(formatted)) > 0) {
        date = String(" - ") + formatted;
      }
    }
    String head(record.title[0] != '\0' ? record.title : "UNTITLED");
    if (record.chapter[0] != '\0') {
      head += " - ";
      head += record.chapter;
    }
    int headChars = maxChars - static_cast<int>(tail.length() + date.length());
    if (headChars < kFooterMinHeadChars) {
      date = "";
      headChars = maxChars - static_cast<int>(tail.length());
    }
    if (headChars <= 0) {
      return fitTiny(tail.c_str() + 3, maxWidthPx, kTinyScale);
    }
    return fitTiny(head.c_str(), headChars * advance - kTinyScale, kTinyScale) + tail + date;
  }

  void renderDeck(Host &host) {
    DisplayManager &display = host.display();
    const int width = display.canvasWidth();
    const uint16_t word = display.themeWord();
    const uint16_t dim = display.themeDim();
    const uint16_t focus = display.themeFocus();

    display.canvasClear();
    if (leaving_) {
      drawCentered(display, "OPENING BOOK", kTitleY + 8, dim, kTinyScale);
      display.canvasFlush();
      return;
    }
    if (buffers_ == nullptr) {
      // Without its buffers the deck can show nothing; say so instead of a
      // blank or misleading card. (Serial has the size that was refused.)
      drawCentered(display, kMsgNoMemory, kTitleY, focus, kTitleScale);
      display.canvasFlush();
      return;
    }

    const CardKind cardKind = kind();
    const size_t count = cardCount();
    String left;
    switch (cardKind) {
      case CardKind::None:
        renderEmpty(host);
        break;
      case CardKind::Return:
        drawCentered(display, "RETURN TO MY PLACE", kTitleY, word, kTitleScale);
        drawCentered(display, "TAP TO GO BACK TO WHERE YOU WERE READING", kSubtitleY, dim, kTinyScale);
        drawCentered(display, "HOLD TO FORGET IT", kHintY, dim, kTinyScale);
        left = bookNameFromPath(buffers_->point.origPath) + " - WORD " +
               String(static_cast<unsigned long>(returnIndex_));
        break;
      case CardKind::Keep:
      case CardKind::Imported:
        if (!recordOk_) {
          drawCentered(display, kMsgUnreadable, kTitleY + 8, focus, kTinyScale);
          drawCentered(display, cardKind == CardKind::Keep ? "HOLD TO DELETE IT" : "CHECK QUOTES.TXT",
                       kSubtitleY, dim, kTinyScale);
          break;
        }
        {
          const QuoteBlock block = measureQuote(display, buffers_->cardText, kCardTextWidthPx);
          const int area = kCardAreaBottom - kCardAreaTop;
          const int top = kCardAreaTop + (block.height < area ? (area - block.height) / 2 : 0);
          drawQuote(display, buffers_->cardText, block, width / 2, top, word);
        }
        break;
    }

    // Footer: a prompt or message takes the whole row; otherwise where the
    // quote is from on the left and the card number on the right.
    if (view_ == View::Confirm) {
      const char *prompt = kPromptDelete;
      if (confirmAction_ == ConfirmAction::ForgetReturn) {
        prompt = kPromptForget;
      } else if (confirmAction_ == ConfirmAction::Return) {
        prompt = kPromptReturn;
      }
      drawCentered(display, prompt, kFooterY, focus, kTinyScale);
    } else if (!message_.isEmpty()) {
      drawCentered(display, message_.c_str(), kFooterY, focus, kTinyScale);
    } else if (count > 0) {
      const String right = String(static_cast<unsigned>(card_ + 1)) + "/" + String(static_cast<unsigned>(count));
      const int rightWidth = display.canvasTinyTextWidth(right, kTinyScale);
      const int leftWidth = width - 2 * kMarginX - rightWidth - kFooterGapPx;
      if (cardKind == CardKind::Keep && recordOk_) {
        left = keepFooter(buffers_->record, leftWidth);
      } else if (cardKind == CardKind::Imported) {
        left = fitTiny(recordOk_ && buffers_->record.title[0] != '\0' ? buffers_->record.title
                                                                    : "IMPORTED QUOTE",
                       leftWidth, kTinyScale);
      } else {
        left = fitTiny(left.c_str(), leftWidth, kTinyScale);
      }
      display.canvasTinyText(left, kMarginX, kFooterY, dim, kTinyScale);
      display.canvasTinyText(right, width - kMarginX - rightWidth, kFooterY, dim, kTinyScale);
    }
    display.canvasFlush();
  }

  Buffers *buffers_ = nullptr;
  ListMenu menu_;
  core::TouchTracker tracker_;
  String message_;
  View view_ = View::Deck;
  ConfirmAction confirmAction_ = ConfirmAction::DeleteKeep;
  StoreStatus status_ = StoreStatus::Ok;
  size_t card_ = 0;
  size_t unsavedRow_ = OptionCount;
  uint32_t returnIndex_ = 0;  // the word the return card would open
  uint32_t messageSinceMs_ = 0;
  uint32_t confirmSinceMs_ = 0;
  bool hasReturn_ = false;
  bool recordOk_ = false;
  bool holdFired_ = false;
  bool leaving_ = false;
  bool sensorOk_ = false;
  bool captureOn_ = true;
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
