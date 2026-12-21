#include "lab/keepsake/KeepsakeCapture.h"

#include <cstring>

#include "lab/core/TinyText.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/keepsake/KeepsakeAlloc.h"
#include "lab/keepsake/KeepsakePrefs.h"
#include "lab/keepsake/KeepsakeStore.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

namespace lab::keepsake {

namespace {

using core::Cue;

// Reader footer notes (tiny font, 43 characters at most).
constexpr char kNoteKeptShake[] = "KEPT - SHAKE AGAIN FOR PREVIOUS";
constexpr char kNoteKeptKnock[] = "KEPT - KNOCK AGAIN FOR PREVIOUS";
constexpr char kNoteSwappedShake[] = "KEPT THE ONE BEFORE - SHAKE TO UNDO";
constexpr char kNoteSwappedKnock[] = "KEPT THE ONE BEFORE - KNOCK TO UNDO";
constexpr char kNoteNotKept[] = "NOT KEPT";
// Paused, nothing replays: the note names the sentence by its first words.
constexpr char kNoteKeptPausedPrefix[] = "KEPT: ";
constexpr char kNoteSwappedPausedPrefix[] = "KEPT INSTEAD: ";
constexpr char kNoteDemoText[] = "NOT SAVED - DEMO TEXT";
constexpr char kNoteAlreadyKept[] = "ALREADY KEPT";
constexpr char kNoteBurst[] = "TOO MANY KEEPS - WAIT A MINUTE";
constexpr char kNoteNoEarlier[] = "NO EARLIER SENTENCE";
constexpr char kNoteEmpty[] = "NOTHING TO KEEP HERE";
constexpr char kNoteNoMemory[] = "KEEP FAILED - OUT OF MEMORY";
constexpr char kNoteSaveFailed[] = "KEEP NOT SAVED - SD CARD ERROR";
constexpr char kNoteExportFailed[] = "KEPT - MARKDOWN FILE NOT WRITTEN";
// A keep written while the reader was closing, when nothing could be shown.
// Said on the next visit to the reader, or by the deck if that opens first.
constexpr char kNoteLostNoCard[] = "LAST KEEP NOT SAVED - NO SD CARD";
constexpr char kNoteLostSaveFailed[] = "LAST KEEP NOT SAVED - SD CARD ERROR";
constexpr char kNoteLostExportFailed[] = "LAST KEEP: MARKDOWN FILE NOT WRITTEN";
constexpr char kNoteNoSensor[] = "NO MOTION SENSOR - SHAKE TO KEEP OFF";
constexpr char kNoteSensorSilent[] = "MOTION SENSOR STOPPED - SHAKE TO KEEP OFF";

static_assert(core::tinyTextOk(kNoteKeptShake) && core::tinyTextOk(kNoteKeptKnock), "tiny font");
static_assert(core::tinyTextOk(kNoteSwappedShake) && core::tinyTextOk(kNoteSwappedKnock), "tiny font");
static_assert(core::tinyTextOk(kNoteNotKept) && core::tinyTextOk(kNoteSwappedPausedPrefix), "tiny font");
static_assert(core::tinyTextOk(kNoteDemoText) && core::tinyTextOk(kNoteBurst), "tiny font");
static_assert(core::tinyTextOk(kNoteNoMemory) && core::tinyTextOk(kNoteSaveFailed), "tiny font");
static_assert(core::tinyTextOk(kNoteExportFailed) && core::tinyTextOk(kNoteLostSaveFailed), "tiny font");
static_assert(core::tinyTextOk(kNoteLostExportFailed) && core::tinyTextOk(kNoteSensorSilent), "tiny font");
static_assert(kKeptNoteMaxChars <= core::kTinyTextMaxChars, "the paused note fits the footer");

bool gSpeakerMissing = false;

bool endsSentence(void *ctx, size_t index) {
  return static_cast<ReaderHookHost *>(ctx)->wordEndsSentence(index);
}

}  // namespace

bool KeepsakeCapture::speakerMissing() { return gSpeakerMissing; }

void KeepsakeCapture::attach(ReaderHookHost &host, uint32_t nowMs) {
  attached_ = true;
  // The switches only change in Lab > Keepsakes, and getting there leaves the
  // reader, so reading them once per visit to the reader is enough.
  Preferences &prefs = host.prefs();
  captureOn_ = prefs.getBool(kPrefCapture, true);
  knockOn_ = prefs.getBool(kPrefKnock, true);
  soundOn_ = prefs.getBool(kPrefSound, true);

  gestures_.reset();
  history_.clear();
  wordCount_ = host.wordCount();
  lastSampleMs_ = nowMs;
  knockRejects_ = gestures_.knock().rejectCount();
  silentWarned_ = false;
  hasPlayed_ = false;

  if (captureOn_) {
    MotionSensor &sensor = MotionSensor::instance();
    if (!sensor.available() && !sensor.begin() && !missingSensorWarned_) {
      missingSensorWarned_ = true;
      Serial.println("[keepsake] no motion sensor: shake and knock capture are off");
      host.showFooterNote(kNoteNoSensor, ui::kProblemNoteMs, true);
      return;
    }
  }
  // The last keep failed to save while the reader was closing: say so now.
  const char *unreported = KeepsakeStore::instance().takeUnreported();
  if (unreported != nullptr) {
    host.showFooterNote(unreported, ui::kProblemNoteMs, true);
  }
}

void KeepsakeCapture::update(ReaderHookHost &host, uint32_t nowMs) {
  if (!attached_) {
    attach(host, nowMs);
  }

  // Remember which word is on screen when. A different word count means a
  // different text: what was remembered no longer applies.
  const size_t count = host.wordCount();
  if (count != wordCount_) {
    wordCount_ = count;
    history_.clear();
    hasPlayed_ = false;
  }
  if (count > 0) {
    history_.record(nowMs, host.currentIndex());
  }
  if (host.isPlaying()) {
    hasPlayed_ = true;
    lastPlayingMs_ = nowMs;
  }

  if (window_.expired(nowMs, gestures_.inProgress(nowMs))) {
    flushPending(host, true);
  }

  if (!captureOn_) {
    return;
  }
  MotionSensor &sensor = MotionSensor::instance();
  if (!sensor.available()) {
    return;
  }

  MotionSample sample;
  if (!sensor.poll(nowMs, sample)) {
    // A healthy sensor delivers at least every 100 ms even when still.
    if (!silentWarned_ && nowMs - lastSampleMs_ > kSensorSilentMs) {
      silentWarned_ = true;
      Serial.println("[keepsake] motion sensor stopped answering: shake and knock capture are off");
      host.showFooterNote(kNoteSensorSilent, ui::kProblemNoteMs, true);
    }
    return;
  }
  lastSampleMs_ = nowMs;
  if (silentWarned_) {
    silentWarned_ = false;
    Serial.println("[keepsake] motion sensor is answering again");
  }

  // The detectors see every sample, so their filters stay current even while
  // capture is not armed.
  const KeepGesture gesture =
      gestures_.feed(sample.ax, sample.ay, sample.az, sample.tMs, knockOn_);
  const KnockDetector &knock = gestures_.knock();
  if (knock.rejectCount() != knockRejects_) {
    knockRejects_ = knock.rejectCount();  // one line per candidate, for the tuning pass
    if (knockOn_) {
      Serial.printf("[keepsake] knock rejected: %s\n", knockRejectName(knock.lastReject()));
    }
  }
  if (gesture == KeepGesture::None) {
    if (gestures_.suppressed()) {
      Serial.println("[keepsake] gesture ignored: the bar has not come to rest since the last one");
    }
    return;
  }
  const bool shook = gesture == KeepGesture::Shake;
  if (!KeepGuard::armed(captureOn_, host.isPlaying(), host.msSinceLastInput())) {
    Serial.printf("[keepsake] %s ignored: paused and untouched for %lu s\n", shook ? "shake" : "knock",
                  static_cast<unsigned long>(host.msSinceLastInput() / 1000));
    return;
  }
  if (!shook) {
    // A finger tapping the glass or a button press is also a knock. Only a
    // pair with no input around it counts.
    const uint32_t patternMs = sample.tMs - gestures_.onsetMs();
    if (host.msSinceLastInput() < patternMs + kKnockInputGuardMs) {
      Serial.println("[keepsake] knock ignored: a touch or button press came with it");
      return;
    }
  }
  onGesture(host, gestures_.onsetMs(), !shook);
}

void KeepsakeCapture::cue(ReaderHookHost &host, Cue c) {
  if (soundOn_ && !host.cue(c)) {
    gSpeakerMissing = true;  // the note still confirms; the deck header says why it was silent
  }
}

// Cue, replay, footer note: in that order. The cue blocks for its length, so
// playing, the current word's time restarts after it, or the reader would
// skip words catching up. Restarting the word on screen moves nothing.
void KeepsakeCapture::say(ReaderHookHost &host, const char *note, uint32_t noteMs, bool urgent, Cue c) {
  cue(host, c);
  if (host.isPlaying()) {
    host.seekAndReplay(host.currentIndex());
  }
  host.showFooterNote(note, noteMs, urgent);
}

void KeepsakeCapture::refuse(ReaderHookHost &host, const char *note, uint32_t noteMs) {
  say(host, note, noteMs, false, Cue::Refused);
}

void KeepsakeCapture::problem(ReaderHookHost &host, const char *note, Cue c) {
  say(host, note, ui::kProblemNoteMs, true, c);
}

void KeepsakeCapture::onGesture(ReaderHookHost &host, uint32_t onsetMs, bool knock) {
  // First, so a finger on the glass cannot scrub or change WPM mid-shake.
  host.cancelTouch();

  if (window_.pending()) {
    // Inside the window: nothing is on the card yet.
    if (window_.onGesture() == SwapAction::Swap) {
      swapToPrevious(host, knock);
    } else {
      undo(host);
    }
    return;
  }
  keep(host, onsetMs, knock);
  gestures_.onKeep(millis());  // after the cue and the redraws, which sample nothing
}

void KeepsakeCapture::keep(ReaderHookHost &host, uint32_t onsetMs, bool knock) {
  if (!host.usingStorageBook()) {
    refuse(host, kNoteDemoText);
    return;
  }
  if (!host.storageReady()) {
    problem(host, ui::kNoSdCard, Cue::Refused);
    return;
  }
  const size_t count = host.wordCount();
  if (count == 0) {
    refuse(host, kNoteEmpty);
    return;
  }

  // Lifting the thumb and then shaking stops the reader before the shake is
  // seen. That is still a reaction to what was playing (SentencePicker.h).
  PickRequest request;
  request.currentIndex = host.currentIndex();
  request.wordCount = count;
  const bool parked = request.currentIndex < count && host.wordEndsSentence(request.currentIndex);
  request.onsetMs = onsetMs;
  request.playing =
      gestureFollowsPlayback(host.isPlaying(), hasPlayed_, lastPlayingMs_, parked, request.onsetMs);
  const KeepSpan span = pickSentence(request, history_, endsSentence, &host);
  if (!span.valid) {
    refuse(host, kNoteEmpty);
    return;
  }

  const uint32_t bookId = bookIdFor(host.bookPath().c_str());
  const uint32_t nowMs = millis();
  switch (guard_.check(bookId, static_cast<uint32_t>(span.start), nowMs)) {
    case KeepVerdict::Duplicate:
      refuse(host, kNoteAlreadyKept);
      return;
    case KeepVerdict::Burst:
      Serial.printf("[keepsake] keep dropped: more than %u in %lu s\n", static_cast<unsigned>(kBurstMaxKeeps),
                    static_cast<unsigned long>(kBurstWindowMs / 1000));
      refuse(host, kNoteBurst);
      return;
    case KeepVerdict::Accept:
      break;
  }

  if (!buildPending(host, span)) {
    return;  // it said why
  }
  guard_.record(bookId, static_cast<uint32_t>(span.start), nowMs);
  window_.onGesture();  // Idle -> Pending
  pendingBookId_ = bookId;
  pendingSpan_ = span;
  Serial.printf("[keepsake] %s: words %lu-%lu%s\n", knock ? "knock" : "shake",
                static_cast<unsigned long>(span.start), static_cast<unsigned long>(span.end),
                span.usedPrevious ? " (previous sentence: new-sentence rule)" : "");
  confirm(host, span, knock ? kNoteKeptKnock : kNoteKeptShake, kNoteKeptPausedPrefix);
  // The window to correct the keep opens now, when the replay starts, not when
  // the shake was recognised: the cue and the redraw came first.
  window_.open(millis());
}

// The second gesture: the reader meant the sentence before the one replayed.
// Whatever happens here, a third gesture inside the window undoes the keep.
void KeepsakeCapture::swapToPrevious(ReaderHookHost &host, bool knock) {
  // Refused, the first keep stays pending and the window restarts, so the
  // refusal note lasts until the keep is written, like the KEPT note it
  // replaces, and the undo still gets the whole window.
  const KeepSpan previous = sentenceBefore(pendingSpan_.start, host.wordCount(), endsSentence, &host);
  if (!previous.valid) {
    refuse(host, kNoteNoEarlier, kSwapWindowMs);
    window_.open(millis());
    gestures_.onKeep(millis());
    return;
  }

  if (guard_.matchesEarlier(pendingBookId_, static_cast<uint32_t>(previous.start))) {
    // The sentence they meant is already on the card; the one held was wrong.
    guard_.forgetLast();
    window_.reset();
    cue(host, Cue::Refused);
    if (host.isPlaying()) {
      host.seekAndReplay(previous.start);
    }
    host.showFooterNote(kNoteAlreadyKept, ui::kNoteMs);
    gestures_.onKeep(millis());
    return;
  }

  const KeepSpan held = pendingSpan_;
  if (!buildPending(host, previous, kSwapWindowMs)) {
    buildPending(host, held);  // nothing usable there: the first keep stands
    window_.open(millis());
    gestures_.onKeep(millis());
    return;
  }
  guard_.replaceLast(pendingBookId_, static_cast<uint32_t>(previous.start));
  pendingSpan_ = previous;
  Serial.printf("[keepsake] swapped to the previous sentence: words %lu-%lu\n",
                static_cast<unsigned long>(previous.start), static_cast<unsigned long>(previous.end));
  confirm(host, previous, knock ? kNoteSwappedKnock : kNoteSwappedShake, kNoteSwappedPausedPrefix);
  window_.open(millis());  // the undo gets the whole window
  gestures_.onKeep(millis());
}

// The third gesture: neither sentence. Nothing was written, so nothing is undone
// on the card; the reader stays where it is.
void KeepsakeCapture::undo(ReaderHookHost &host) {
  guard_.forgetLast();
  Serial.println("[keepsake] undone: nothing kept");
  say(host, kNoteNotKept, ui::kNoteMs, false, Cue::Tick);
  gestures_.onKeep(millis());
}

// Cue, replay, footer note: in that order. The cue blocks for its length, so
// it comes before the replay restarts word timing. The note stays up for the
// whole window: when it goes, the keep has been written. Paused, nothing moves
// and nothing replays, so the note itself says which sentence was taken.
void KeepsakeCapture::confirm(ReaderHookHost &host, const KeepSpan &span, const char *playingNote,
                              const char *pausedPrefix) {
  cue(host, Cue::Confirm);
  if (host.isPlaying()) {
    host.seekAndReplay(span.start);
    host.showFooterNote(playingNote, kSwapWindowMs);
  } else {
    char note[kKeptNoteMaxChars + 1];
    keptNote(pausedPrefix, pending_->text, kKeptNoteMaxChars, note, sizeof(note));
    host.showFooterNote(note, kSwapWindowMs);
  }
}

bool KeepsakeCapture::buildPending(ReaderHookHost &host, const KeepSpan &span, uint32_t refuseMs) {
  if (pending_ == nullptr) {
    pending_ = allocateBuffers<KeepRecord>("the pending keep");
    if (pending_ == nullptr) {
      problem(host, kNoteNoMemory, Cue::Error);
      return false;
    }
  }
  const size_t count = host.wordCount();
  if (count == 0 || span.start >= count || span.end >= count || span.end < span.start) {
    refuse(host, kNoteEmpty, refuseMs);
    return false;
  }

  // A stored text that opens with "..." means "cut here". A sentence whose own
  // first word is a bare "..." would read the same and fail the jump check
  // (the word at wordIndex must be the first word of the text), so the quote
  // starts at the first real word.
  size_t first = span.start;
  if (!span.trimmedStart) {
    while (first < span.end && host.wordAt(first) == kEllipsis) {
      ++first;
    }
  }

  KeepRecord &record = *pending_;
  record.epoch = clock::epochUtc();  // 0 when the clock is not set: no date is shown
  // The path is how a jump finds the book again: byte for byte, or not at all.
  const String path = host.bookPath();
  if (copyPath(path.c_str(), record.bookPath, sizeof(record.bookPath)) == 0 && !path.isEmpty()) {
    Serial.printf("[keepsake] book path cannot be stored (%u bytes); this keep will have no book to open\n",
                  static_cast<unsigned>(path.length()));
  }
  sanitizeField(host.bookTitle().c_str(), record.title, sizeof(record.title));
  sanitizeField(host.chapterLabel().c_str(), record.chapter, sizeof(record.chapter));
  if (std::strcmp(record.chapter, record.title) == 0) {
    // A book with no chapter markers reports its title as the chapter. Saying
    // it twice only crowds the card footer and the Markdown line.
    record.chapter[0] = '\0';
  }
  record.wordIndex = static_cast<uint32_t>(first);
  record.percent = static_cast<uint8_t>((static_cast<uint64_t>(first) * 100u) / count);
  record.imported = false;

  QuoteBuilder text(record.text, sizeof(record.text));
  if (span.trimmedStart) {
    text.addEllipsis();
  }
  for (size_t index = first; index <= span.end; ++index) {
    if (!text.add(host.wordAt(index).c_str())) {
      break;  // buffer full: finish() closes with "..."
    }
  }
  const bool anyWords = text.wordCount() > 0;
  text.finish(span.trimmedEnd);
  if (!anyWords) {
    refuse(host, kNoteEmpty, refuseMs);
    return false;
  }
  return true;
}

// Writes the pending keep. The window is already closed (or the reader is
// closing); pending_ holds what was confirmed.
void KeepsakeCapture::flushPending(ReaderHookHost &host, bool readerOpen) {
  if (pending_ == nullptr) {
    return;
  }
  KeepsakeStore &store = KeepsakeStore::instance();
  const StoreStatus status = store.append(*pending_, host.storageReady());
  if (status != StoreStatus::Ok) {
    // Not on the card, so it may be kept again and does not count as a keep.
    guard_.forgetLast();
  }
  if (!readerOpen) {
    // The reader is closing: nothing may be drawn on it now. The reader was
    // told KEPT, so a failure is held for the next screen that can say it.
    if (status == StoreStatus::NoCard) {
      store.noteUnreported(kNoteLostNoCard);
    } else if (status != StoreStatus::Ok) {
      store.noteUnreported(kNoteLostSaveFailed);
    } else if (store.exportFailed()) {
      store.noteUnreported(kNoteLostExportFailed);
    }
    return;
  }

  // The write stalled the loop for a moment. A failure's cue blocks too, so
  // problem() restarts the current word's time after it (cue, replay, note);
  // otherwise it restarts here, so the reader does not skip words catching up.
  if (status == StoreStatus::NoCard) {
    problem(host, ui::kNoSdCard, Cue::Error);
    return;
  }
  if (status != StoreStatus::Ok) {
    problem(host, kNoteSaveFailed, Cue::Error);
    return;
  }
  if (host.isPlaying()) {
    host.seekAndReplay(host.currentIndex());
  }
  if (store.exportFailed()) {
    host.showFooterNote(kNoteExportFailed, ui::kProblemNoteMs, true);
  }
}

void KeepsakeCapture::onReaderLeave(ReaderHookHost &host) {
  // Standby, power off, a menu: write what is held while the card is still there.
  if (window_.pending()) {
    window_.reset();
    flushPending(host, false);
  }
  attached_ = false;
  history_.clear();
  gestures_.reset();
  hasPlayed_ = false;
}

}  // namespace lab::keepsake
