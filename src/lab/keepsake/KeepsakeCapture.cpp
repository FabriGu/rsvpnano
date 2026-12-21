#include "lab/keepsake/KeepsakeCapture.h"

#include <cstring>

#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/keepsake/KeepsakeAlloc.h"
#include "lab/keepsake/KeepsakePrefs.h"
#include "lab/keepsake/KeepsakeStore.h"

namespace lab::keepsake {

namespace {

// Footer notes. The reader footer uses the 5x7 font: upper case, no '='.
constexpr char kNoteKeptShake[] = "KEPT - SHAKE AGAIN FOR PREVIOUS";
constexpr char kNoteKeptKnock[] = "KEPT - KNOCK AGAIN FOR PREVIOUS";
constexpr char kNoteKeptPrevious[] = "KEPT THE SENTENCE BEFORE";
// Paused, nothing replays: the note names the sentence by its first words.
constexpr char kNoteKeptPausedPrefix[] = "KEPT: ";
constexpr char kNoteSwappedPausedPrefix[] = "KEPT INSTEAD: ";
constexpr char kNoteDemoText[] = "NOT SAVED - DEMO TEXT";
constexpr char kNoteNoCard[] = "NO SD CARD";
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
constexpr char kEllipsisWord[] = "...";

bool endsSentence(void *ctx, size_t index) {
  return static_cast<ReaderHookHost *>(ctx)->wordEndsSentence(index);
}

}  // namespace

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
  silentWarned_ = false;
  hasPlayed_ = false;

  bool noteShown = false;
  if (captureOn_) {
    MotionSensor &sensor = MotionSensor::instance();
    if (!sensor.available() && !sensor.begin() && !missingSensorWarned_) {
      missingSensorWarned_ = true;
      Serial.println("[keepsake] no motion sensor: shake and knock capture are off");
      host.showFooterNote(kNoteNoSensor, kErrorNoteMs);
      noteShown = true;
    }
  }
  if (!noteShown) {
    // The last keep failed to save while the reader was closing: say so now.
    const char *unreported = KeepsakeStore::instance().takeUnreported();
    if (unreported != nullptr) {
      host.showFooterNote(unreported, kErrorNoteMs);
    }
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

  if (pendingActive_ && swapWindowClosed(nowMs, pendingSinceMs_, gestures_.inProgress(nowMs))) {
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
      host.showFooterNote(kNoteSensorSilent, kErrorNoteMs);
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
  if (gesture == KeepGesture::None) {
    if (gestures_.suppressed()) {
      Serial.println("[keepsake] gesture ignored: the bar has not come to rest since the last keep");
    }
    return;
  }
  const bool shook = gesture == KeepGesture::Shake;
  if (!KeepGuard::armed(captureOn_, host.isPlaying(), host.msSinceLastInput())) {
    Serial.printf("[keepsake] %s ignored: paused and untouched for %lu s\n", shook ? "shake" : "knock",
                  static_cast<unsigned long>(host.msSinceLastInput() / 1000));
    return;
  }
  if (shook) {
    onGesture(host, nowMs, gestures_.onsetMs(), false);
    return;
  }

  // A finger tapping the glass or a button press is also a knock. Only a pair
  // with no input around it counts.
  const uint32_t patternMs = sample.tMs - gestures_.onsetMs();
  if (host.msSinceLastInput() < patternMs + kKnockInputGuardMs) {
    Serial.println("[keepsake] knock ignored: a touch or button press came with it");
    return;
  }
  onGesture(host, nowMs, gestures_.onsetMs(), true);
}

void KeepsakeCapture::onGesture(ReaderHookHost &host, uint32_t nowMs, uint32_t onsetMs, bool knock) {
  // First, so a finger on the glass cannot scrub or change WPM mid-shake.
  host.cancelTouch();

  if (!host.usingStorageBook()) {
    host.showFooterNote(kNoteDemoText, kNoteMs);
    return;
  }
  if (!host.storageReady()) {
    host.showFooterNote(kNoteNoCard, kErrorNoteMs);
    return;
  }
  const size_t count = host.wordCount();
  if (count == 0) {
    host.showFooterNote(kNoteEmpty, kNoteMs);
    return;
  }

  if (pendingActive_) {
    // Inside the swap window (the pending keep is written when it closes).
    if (!pendingSwapped_) {
      swapToPrevious(host);
    }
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
    host.showFooterNote(kNoteEmpty, kNoteMs);
    return;
  }

  const String path = host.bookPath();
  const uint32_t bookId = bookIdFor(path.c_str());
  switch (guard_.check(bookId, static_cast<uint32_t>(span.start), nowMs)) {
    case KeepVerdict::Duplicate:
      host.showFooterNote(kNoteAlreadyKept, kNoteMs);
      return;
    case KeepVerdict::Burst:
      Serial.println("[keepsake] keep dropped: more than 3 in a minute");
      host.showFooterNote(kNoteBurst, kErrorNoteMs);
      return;
    case KeepVerdict::Accept:
      break;
  }

  if (!buildPending(host, span)) {
    return;  // it said why
  }
  guard_.record(bookId, static_cast<uint32_t>(span.start), nowMs);
  pendingActive_ = true;
  pendingSwapped_ = false;
  pendingBookId_ = bookId;
  pendingSpan_ = span;
  Serial.printf("[keepsake] %s: words %lu-%lu%s\n", knock ? "knock" : "shake",
                static_cast<unsigned long>(span.start), static_cast<unsigned long>(span.end),
                span.usedPrevious ? " (previous sentence: new-sentence rule)" : "");
  confirm(host, span, knock ? kNoteKeptKnock : kNoteKeptShake, kNoteKeptPausedPrefix);
  // The window to correct the keep opens now, when the replay starts, not when
  // the shake was recognised: the beep and the redraw came first.
  pendingSinceMs_ = millis();
}

// The second gesture: the reader meant the sentence before the one replayed.
void KeepsakeCapture::swapToPrevious(ReaderHookHost &host) {
  const KeepSpan previous = sentenceBefore(pendingSpan_.start, host.wordCount(), endsSentence, &host);
  if (!previous.valid) {
    host.showFooterNote(kNoteNoEarlier, kNoteMs);
    return;
  }
  pendingSwapped_ = true;

  if (guard_.matchesEarlier(pendingBookId_, static_cast<uint32_t>(previous.start))) {
    // The sentence they meant is already on the card; the one held was wrong.
    guard_.forgetLast();
    pendingActive_ = false;
    if (host.isPlaying()) {
      host.seekAndReplay(previous.start);
    }
    host.showFooterNote(kNoteAlreadyKept, kNoteMs);
    gestures_.onKeep(millis());
    return;
  }

  const KeepSpan held = pendingSpan_;
  if (!buildPending(host, previous)) {
    // Nothing usable there: the first keep stands.
    buildPending(host, held);
    return;
  }
  guard_.replaceLast(pendingBookId_, static_cast<uint32_t>(previous.start));
  pendingSpan_ = previous;
  Serial.printf("[keepsake] swapped to the previous sentence: words %lu-%lu\n",
                static_cast<unsigned long>(previous.start), static_cast<unsigned long>(previous.end));
  confirm(host, previous, kNoteKeptPrevious, kNoteSwappedPausedPrefix);
}

// Beep, replay, footer note: in that order. The beep blocks for about 120 ms,
// so it comes before the replay restarts word timing. Paused, nothing moves
// and nothing replays, so the note itself says which sentence was taken.
void KeepsakeCapture::confirm(ReaderHookHost &host, const KeepSpan &span, const char *playingNote,
                              const char *pausedPrefix) {
  if (soundOn_) {
    host.cue(lab::core::Cue::Confirm);  // a missing speaker is logged; the note and replay still confirm
  }
  if (host.isPlaying()) {
    host.seekAndReplay(span.start);
    host.showFooterNote(playingNote, kNoteMs);
  } else {
    char note[kKeptNoteMaxChars + 1];
    keptNote(pausedPrefix, pending_->text, kKeptNoteMaxChars, note, sizeof(note));
    host.showFooterNote(note, kPausedNoteMs);
  }
  gestures_.onKeep(millis());  // after the beep and the redraws, which sample nothing
}

bool KeepsakeCapture::buildPending(ReaderHookHost &host, const KeepSpan &span) {
  if (pending_ == nullptr) {
    pending_ = allocateBuffers<KeepRecord>("the pending keep");
    if (pending_ == nullptr) {
      host.showFooterNote(kNoteNoMemory, kErrorNoteMs);
      return false;
    }
  }
  const size_t count = host.wordCount();
  if (count == 0 || span.start >= count || span.end >= count || span.end < span.start) {
    host.showFooterNote(kNoteEmpty, kNoteMs);
    return false;
  }

  // A stored text that opens with "..." means "cut here". A sentence whose own
  // first word is a bare "..." would read the same and fail the jump check
  // (the word at wordIndex must be the first word of the text), so the quote
  // starts at the first real word.
  size_t first = span.start;
  if (!span.trimmedStart) {
    while (first < span.end && host.wordAt(first) == kEllipsisWord) {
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
    host.showFooterNote(kNoteEmpty, kNoteMs);
    return false;
  }
  return true;
}

void KeepsakeCapture::flushPending(ReaderHookHost &host, bool readerOpen) {
  if (!pendingActive_ || pending_ == nullptr) {
    pendingActive_ = false;
    return;
  }
  pendingActive_ = false;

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

  // The write stalled the loop for a moment. Restart the current word's time
  // so the reader does not skip words catching up.
  if (host.isPlaying()) {
    host.seekAndReplay(host.currentIndex());
  }
  if (status == StoreStatus::NoCard) {
    host.showFooterNote(kNoteNoCard, kErrorNoteMs);
  } else if (status != StoreStatus::Ok) {
    host.showFooterNote(kNoteSaveFailed, kErrorNoteMs);
  } else if (store.exportFailed()) {
    host.showFooterNote(kNoteExportFailed, kErrorNoteMs);
  }
}

void KeepsakeCapture::onReaderLeave(ReaderHookHost &host) {
  // Standby, power off, a menu: write what is held while the card is still there.
  flushPending(host, false);
  attached_ = false;
  history_.clear();
  gestures_.reset();
  hasPlayed_ = false;
}

}  // namespace lab::keepsake
