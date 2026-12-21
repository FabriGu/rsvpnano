#pragma once

#include "lab/LabMode.h"
#include "lab/keepsake/core/KeepGestures.h"
#include "lab/keepsake/core/KeepGuard.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/SentencePicker.h"
#include "lab/keepsake/core/SwapWindow.h"
#include "lab/ui/LabUi.h"

namespace lab::keepsake {

// Shake (or double knock) while reading to keep the sentence that just landed.
//
// Runs every loop while the reader is paused or playing. A gesture picks the
// sentence the reader meant (SentencePicker), holds it as the pending keep,
// plays the Confirm cue, replays it and says so in the footer for the whole
// swap window. Inside the window a second gesture swaps the pending keep for
// the sentence before it and a third keeps neither (SwapWindow). The pending
// keep is written to the SD card when the window closes, or at once when the
// reader is left. After every gesture the bar has to come to rest before the
// next one counts (KeepGestures), so one long shake is one keep.
class KeepsakeCapture final : public ReaderHook {
 public:
  void update(ReaderHookHost &host, uint32_t nowMs) override;
  void onReaderLeave(ReaderHookHost &host) override;

  // A cue failed for want of a speaker (this boot). The deck says so.
  static bool speakerMissing();

 private:
  void attach(ReaderHookHost &host, uint32_t nowMs);
  void onGesture(ReaderHookHost &host, uint32_t onsetMs, bool knock);
  void keep(ReaderHookHost &host, uint32_t onsetMs, bool knock);
  void swapToPrevious(ReaderHookHost &host, bool knock);
  void undo(ReaderHookHost &host);
  // False when the span gives nothing to keep; it said why, for refuseMs.
  bool buildPending(ReaderHookHost &host, const KeepSpan &span, uint32_t refuseMs = ui::kNoteMs);
  void confirm(ReaderHookHost &host, const KeepSpan &span, const char *playingNote,
               const char *pausedPrefix);
  void say(ReaderHookHost &host, const char *note, uint32_t noteMs, bool urgent, core::Cue c);
  void refuse(ReaderHookHost &host, const char *note, uint32_t noteMs = ui::kNoteMs);
  void problem(ReaderHookHost &host, const char *note, core::Cue cue);
  void cue(ReaderHookHost &host, core::Cue c);
  void flushPending(ReaderHookHost &host, bool readerOpen);

  KeepGestures gestures_;
  WordHistory history_;
  KeepGuard guard_;
  SwapWindow window_;
  KeepRecord *pending_ = nullptr;  // PSRAM, allocated on the first keep
  KeepSpan pendingSpan_;
  uint32_t pendingBookId_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastPlayingMs_ = 0;     // last loop in which the reader was playing
  uint32_t knockRejects_ = 0;      // KnockDetector::rejectCount() last logged
  size_t wordCount_ = 0;
  bool attached_ = false;
  bool captureOn_ = true;
  bool knockOn_ = true;
  bool soundOn_ = true;
  bool hasPlayed_ = false;         // lastPlayingMs_ means something
  bool silentWarned_ = false;
  bool missingSensorWarned_ = false;  // once per boot
};

}  // namespace lab::keepsake
