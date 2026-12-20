#include "lab/keepsake/core/SentencePicker.h"

namespace lab::keepsake {

void WordHistory::clear() {
  head_ = 0;
  count_ = 0;
}

const WordHistory::Entry &WordHistory::at(size_t position) const {
  const size_t oldest = (head_ + kWordHistorySize - count_) % kWordHistorySize;
  return entries_[(oldest + position) % kWordHistorySize];
}

void WordHistory::record(uint32_t ms, size_t index) {
  const uint32_t word = static_cast<uint32_t>(index);
  if (count_ > 0 && at(count_ - 1).index == word) {
    return;
  }
  entries_[head_].ms = ms;
  entries_[head_].index = word;
  head_ = (head_ + 1) % kWordHistorySize;
  if (count_ < kWordHistorySize) {
    ++count_;
  }
}

int WordHistory::positionAt(uint32_t tMs) const {
  // Signed differences keep this right across the 49-day millis() wrap.
  for (size_t position = count_; position > 0; --position) {
    if (static_cast<int32_t>(tMs - at(position - 1).ms) >= 0) {
      return static_cast<int>(position - 1);
    }
  }
  return -1;
}

bool WordHistory::wordAt(uint32_t tMs, size_t &index) const {
  if (count_ == 0) {
    return false;
  }
  const int position = positionAt(tMs);
  index = at(position < 0 ? 0 : static_cast<size_t>(position)).index;
  return true;
}

bool WordHistory::runStartMs(uint32_t tMs, size_t first, size_t last, uint32_t &startMs) const {
  int position = positionAt(tMs);
  if (position < 0) {
    return false;
  }
  const Entry *entry = &at(static_cast<size_t>(position));
  if (entry->index < first || entry->index > last) {
    return false;
  }
  while (position > 0) {
    const Entry &earlier = at(static_cast<size_t>(position - 1));
    // A larger word number further back means the reader jumped backwards in
    // between (a replay): this pass starts here.
    if (earlier.index < first || earlier.index > last || earlier.index > entry->index) {
      startMs = entry->ms;
      return true;
    }
    entry = &earlier;
    --position;
  }
  // Reached the oldest thing remembered. That is the start of the pass only
  // if it is the first word itself; otherwise the pass began before it.
  if (entry->index != first) {
    return false;
  }
  startMs = entry->ms;
  return true;
}

KeepSpan sentenceAround(size_t anchor, size_t wordCount, EndsSentenceFn endsSentence, void *ctx) {
  KeepSpan span;
  if (wordCount == 0 || endsSentence == nullptr) {
    return span;
  }
  if (anchor >= wordCount) {
    anchor = wordCount - 1;
  }

  // Backwards: the sentence starts after the nearest earlier sentence end.
  size_t start = anchor;
  bool foundStart = false;
  for (size_t scanned = 0;; ++scanned) {
    if (start == 0) {
      foundStart = true;
      break;
    }
    if (scanned == kMaxSentenceScanWords) {
      break;
    }
    if (endsSentence(ctx, start - 1)) {
      foundStart = true;
      break;
    }
    --start;
  }

  // Forwards: up to and including the word that ends it.
  size_t end = anchor;
  bool foundEnd = false;
  for (size_t scanned = 0;; ++scanned) {
    if (end + 1 >= wordCount) {
      foundEnd = true;
      break;
    }
    if (scanned == kMaxSentenceScanWords) {
      break;
    }
    if (endsSentence(ctx, end)) {
      foundEnd = true;
      break;
    }
    ++end;
  }

  span.trimmedStart = !foundStart;
  span.trimmedEnd = !foundEnd;
  if (end - start + 1 > kMaxSentenceScanWords) {
    if (anchor - start > kTrimWordsEachSide) {
      start = anchor - kTrimWordsEachSide;
      span.trimmedStart = true;
    }
    if (end - anchor > kTrimWordsEachSide) {
      end = anchor + kTrimWordsEachSide;
      span.trimmedEnd = true;
    }
  }
  span.start = start;
  span.end = end;
  span.valid = true;
  return span;
}

KeepSpan sentenceBefore(size_t start, size_t wordCount, EndsSentenceFn endsSentence, void *ctx) {
  if (start == 0 || start > wordCount) {
    return KeepSpan{};
  }
  return sentenceAround(start - 1, wordCount, endsSentence, ctx);
}

bool gestureFollowsPlayback(bool playingNow, bool hasPlayed, uint32_t lastPlayingMs,
                            bool parkedAtSentenceEnd, uint32_t &onsetMs) {
  if (playingNow) {
    return true;
  }
  if (!hasPlayed || parkedAtSentenceEnd) {
    return false;
  }
  const int32_t stoppedBeforeOnsetMs = static_cast<int32_t>(onsetMs - lastPlayingMs);
  if (stoppedBeforeOnsetMs >= static_cast<int32_t>(kPauseToGestureMs)) {
    return false;
  }
  if (stoppedBeforeOnsetMs > 0) {
    onsetMs = lastPlayingMs;
  }
  return true;
}

KeepSpan pickSentence(const PickRequest &request, const WordHistory &history,
                      EndsSentenceFn endsSentence, void *ctx) {
  if (request.wordCount == 0) {
    return KeepSpan{};
  }

  size_t anchor = request.currentIndex;
  const uint32_t anchorMs = request.onsetMs - kKeepReactionMs;
  if (request.playing) {
    size_t shown = 0;
    if (history.wordAt(anchorMs, shown)) {
      anchor = shown;
    }
  }
  if (anchor >= request.wordCount) {
    anchor = request.wordCount - 1;
  }

  const KeepSpan span = sentenceAround(anchor, request.wordCount, endsSentence, ctx);
  if (!request.playing || !span.valid || span.trimmedStart || span.start == 0) {
    return span;
  }

  bool justStarted = anchor - span.start < kNewSentenceGraceWords;
  if (!justStarted) {
    uint32_t startedMs = 0;
    if (history.runStartMs(anchorMs, span.start, anchor, startedMs)) {
      justStarted = anchorMs - startedMs < kNewSentenceGraceMs;
    }
  }
  if (!justStarted) {
    return span;
  }

  KeepSpan previous = sentenceBefore(span.start, request.wordCount, endsSentence, ctx);
  if (!previous.valid) {
    return span;
  }
  previous.usedPrevious = true;
  return previous;
}

}  // namespace lab::keepsake
