#include "lab/pager/core/WordPacer.h"

#include <cstring>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

// Finds the next word at or after `cursor`. Returns its start (nullptr at the
// end of the text) and sets `length`.
const char *nextWord(const char *cursor, size_t &length) {
  while (*cursor != '\0' && isSpace(*cursor)) {
    ++cursor;
  }
  if (*cursor == '\0') {
    length = 0;
    return nullptr;
  }
  const char *end = cursor;
  while (*end != '\0' && !isSpace(*end)) {
    ++end;
  }
  length = static_cast<size_t>(end - cursor);
  return cursor;
}

// Copies one word, ellipsizing past kMaxTokenChars. Returns the copied length,
// or 0 when `cap` cannot hold the (possibly shortened) word.
size_t copyWord(const char *word, size_t length, char *out, size_t cap) {
  const bool tooLong = length > kMaxTokenChars;
  const size_t outLength = tooLong ? kMaxTokenChars : length;
  if (out == nullptr || cap < outLength + 1) {
    return 0;
  }
  if (tooLong) {
    std::memcpy(out, word, kMaxTokenChars - 3);
    std::memcpy(out + kMaxTokenChars - 3, "...", 3);
  } else {
    std::memcpy(out, word, length);
  }
  out[outLength] = '\0';
  return outLength;
}

}  // namespace

size_t countWords(const char *text) {
  if (text == nullptr) {
    return 0;
  }
  size_t count = 0;
  size_t length = 0;
  for (const char *word = nextWord(text, length); word != nullptr;
       word = nextWord(word + length, length)) {
    ++count;
  }
  return count;
}

bool wordAt(const char *text, size_t index, char *out, size_t cap) {
  if (out != nullptr && cap > 0) {
    out[0] = '\0';
  }
  if (text == nullptr) {
    return false;
  }
  size_t length = 0;
  size_t current = 0;
  for (const char *word = nextWord(text, length); word != nullptr;
       word = nextWord(word + length, length)) {
    if (current == index) {
      return copyWord(word, length, out, cap) > 0;
    }
    ++current;
  }
  return false;
}

size_t firstWords(const char *text, size_t maxWords, char *out, size_t cap) {
  if (out == nullptr || cap == 0) {
    return 0;
  }
  out[0] = '\0';
  if (text == nullptr) {
    return 0;
  }
  size_t used = 0;
  size_t outLength = 0;
  size_t length = 0;
  for (const char *word = nextWord(text, length); word != nullptr && used < maxWords;
       word = nextWord(word + length, length)) {
    const size_t separator = used > 0 ? 1 : 0;
    if (outLength + separator >= cap) {
      break;
    }
    const size_t copied = copyWord(word, length, out + outLength + separator, cap - outLength - separator);
    if (copied == 0) {
      out[outLength] = '\0';
      break;
    }
    if (separator != 0) {
      out[outLength] = ' ';
    }
    outLength += separator + copied;
    ++used;
  }
  return used;
}

bool isStaticMessage(const char *text) { return countWords(text) <= kStaticWords; }

size_t cardHeadline(const char *text, char *out, size_t cap) {
  for (size_t words = kStaticWords; words > 1; --words) {
    const size_t used = firstWords(text, words, out, cap);
    if (used < words) {
      continue;  // did not fit the buffer; try fewer
    }
    if (tinyTextWidth(std::strlen(out), kTinyScaleMin) <= kLargeTextMaxWidthPx) {
      return used;
    }
  }
  return firstWords(text, 1, out, cap);
}

void WordPacer::start(uint32_t nowMs, uint16_t wpm, size_t wordCount) {
  uint16_t clamped = wpm;
  if (clamped < kReplayMinWpm) {
    clamped = kReplayMinWpm;
  } else if (clamped > kReplayMaxWpm) {
    clamped = kReplayMaxWpm;
  }
  intervalMs_ = 60000u / clamped;
  startMs_ = nowMs;
  wordCount_ = wordCount;
  active_ = wordCount > 0;
}

size_t WordPacer::index(uint32_t nowMs) const {
  if (wordCount_ == 0) {
    return 0;
  }
  const size_t position = static_cast<size_t>(elapsedMs(nowMs, startMs_) / intervalMs_);
  return position < wordCount_ ? position : wordCount_ - 1;
}

bool WordPacer::done(uint32_t nowMs) const {
  if (!active_) {
    return true;
  }
  return elapsedMs(nowMs, startMs_) >= static_cast<uint32_t>(wordCount_) * intervalMs_ + kReplayTailMs;
}

}  // namespace lab::pager
