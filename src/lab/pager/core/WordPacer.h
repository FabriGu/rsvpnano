#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

// Splitting a message into words and timing a one-word-at-a-time replay.
// The functions scan the text each time (it is at most 500 characters), so
// nothing is stored per message.
namespace lab::pager {

// Room for one ellipsized word.
constexpr size_t kWordBufferSize = kMaxTokenChars + 1;
// Room for a card headline: kStaticWords ellipsized words and the spaces between.
constexpr size_t kHeadlineBufferSize = kStaticWords * (kMaxTokenChars + 1);

size_t countWords(const char *text);

// Copies word `index` (0-based) into `out`. A word longer than kMaxTokenChars
// keeps its first characters and ends in "...". False when there is no such word.
bool wordAt(const char *text, size_t index, char *out, size_t cap);

// Joins the first `maxWords` words with single spaces (each one ellipsized as
// above). Returns how many words were used; fewer than asked when `cap` is
// too small for another whole word.
size_t firstWords(const char *text, size_t maxWords, char *out, size_t cap);

// kStaticWords words or fewer: the whole message fits on the card, no replay.
bool isStaticMessage(const char *text);

// The card headline: as many of the first kStaticWords words as fit the
// large-text width at the smallest tiny scale (always at least one). Returns
// the number of words used.
size_t cardHeadline(const char *text, char *out, size_t cap);

// Word timing for the replay. Time-based, so a late loop skips ahead instead
// of drifting.
class WordPacer {
 public:
  void start(uint32_t nowMs, uint16_t wpm, size_t wordCount);
  void stop() { active_ = false; }

  bool active() const { return active_; }
  size_t wordCount() const { return wordCount_; }
  uint32_t intervalMs() const { return intervalMs_; }
  // The word to show now (clamped to the last one).
  size_t index(uint32_t nowMs) const;
  // True once the last word has had its interval plus kReplayTailMs.
  bool done(uint32_t nowMs) const;

 private:
  bool active_ = false;
  uint32_t startMs_ = 0;
  uint32_t intervalMs_ = 200;
  size_t wordCount_ = 0;
};

}  // namespace lab::pager
