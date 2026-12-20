#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// "Does word `index` end a sentence?" The capture hook answers with
// ReaderHookHost::wordEndsSentence; tests answer from a table.
using EndsSentenceFn = bool (*)(void *ctx, size_t index);

// Which word was on screen when: a ring of the last kWordHistorySize changes.
// The shake is recognised a few hundred milliseconds after the reader meant
// it, so the sentence is chosen from where the reader was then, not now.
class WordHistory {
 public:
  void clear();
  // Word `index` went on screen at `ms`. Repeats of the newest word are ignored.
  void record(uint32_t ms, size_t index);
  size_t size() const { return count_; }

  // The word on screen at `tMs`: the newest entry at or before it, or the
  // oldest entry when `tMs` is older than everything remembered. False when
  // nothing is remembered.
  bool wordAt(uint32_t tMs, size_t &index) const;

  // When the reader's current pass over words [first, last] began, looking
  // back from `tMs`. False when that is unknown: nothing remembered, or the
  // pass started before the oldest entry.
  bool runStartMs(uint32_t tMs, size_t first, size_t last, uint32_t &startMs) const;

 private:
  struct Entry {
    uint32_t ms = 0;
    uint32_t index = 0;
  };
  // Position (0 = oldest) of the newest entry at or before tMs, or -1.
  int positionAt(uint32_t tMs) const;
  const Entry &at(size_t position) const;

  Entry entries_[kWordHistorySize];
  size_t head_ = 0;   // next slot to write
  size_t count_ = 0;
};

// The words a keep covers. `start` is where the replay begins and the word
// index stored with the keep.
struct KeepSpan {
  size_t start = 0;
  size_t end = 0;             // inclusive
  bool trimmedStart = false;  // text opens with "..."
  bool trimmedEnd = false;    // text closes with "..."
  bool usedPrevious = false;  // the new-sentence rule stepped back one sentence
  bool valid = false;
};

// The sentence containing `anchor`. Looks at no more than kMaxSentenceScanWords
// words each way; a sentence longer than that is cut to kTrimWordsEachSide
// words either side of the anchor.
KeepSpan sentenceAround(size_t anchor, size_t wordCount, EndsSentenceFn endsSentence, void *ctx);

// The sentence that ends just before `start`. Invalid when `start` is 0.
KeepSpan sentenceBefore(size_t start, size_t wordCount, EndsSentenceFn endsSentence, void *ctx);

struct PickRequest {
  bool playing = false;      // see gestureFollowsPlayback
  uint32_t onsetMs = 0;      // first threshold crossing of the shake or knock
  size_t currentIndex = 0;
  size_t wordCount = 0;
};

// Whether a gesture answers what was PLAYING, and from when.
//
// Usually that is simply "the reader is playing". But with hold-to-play the
// natural move is to lift the thumb and then shake: by the time the shake is
// recognised the reader has stopped, a word or two into the next sentence.
// If playback stopped less than kPauseToGestureMs before the gesture began,
// the gesture is still a reaction to what was playing, and lifting the thumb
// was the start of it: `onsetMs` is moved back to the moment playback stopped.
// Paused for longer than that, the reader is pointing at the word on screen.
// So is a reader parked on the last word of a sentence (what "Pause mode:
// Sentence" does): that sentence is the one on screen and the one meant.
bool gestureFollowsPlayback(bool playingNow, bool hasPlayed, uint32_t lastPlayingMs,
                            bool parkedAtSentenceEnd, uint32_t &onsetMs);

// Which sentence a keep means.
//
// Paused: the sentence around the current word. Playing: the sentence around
// the word that was on screen kKeepReactionMs before the gesture began; if
// that word is within the first kNewSentenceGraceWords of its sentence, or the
// sentence had been on screen for less than kNewSentenceGraceMs, the reader
// was still reacting to the sentence before it, and that one is chosen.
KeepSpan pickSentence(const PickRequest &request, const WordHistory &history,
                      EndsSentenceFn endsSentence, void *ctx);

}  // namespace lab::keepsake
