#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

// Small text helpers shared by the Pager's logic, its HTTP replies and its
// screens. Fixed buffers only.
namespace lab::pager {

// Copies at most cap - 1 bytes and always terminates. Returns the length.
size_t copyText(char *out, size_t cap, const char *in);

// Maps a Unicode code point to the byte the reader fonts use for it. The
// firmware passes LatinText::storageByteForCodepoint; tests pass nothing.
using CodepointMap = bool (*)(uint32_t codepoint, uint8_t &byte);

// Turns UTF-8 from the network into bytes the fonts can draw:
//  - control characters, tabs and line breaks become spaces; runs of spaces
//    collapse to one and the ends are trimmed (so the text is one log field);
//  - typographic quotes, dashes and the ellipsis become plain ASCII;
//  - other characters go through `map`, or, without one, Latin-1 letters keep
//    their byte; anything still unknown (emoji, invalid UTF-8) becomes '?'.
// Writes at most maxChars bytes (and never more than cap - 1). Returns the length.
size_t foldText(const char *utf8, char *out, size_t cap, size_t maxChars,
                CodepointMap map = nullptr);

// True when the 5x7 "tiny" font has this glyph (space ! " # % & ' ( ) * + , -
// . / 0-9 : ; < > ? A-Z a-z _). Must match DisplayManager's table; the
// firmware checks that at entry and reports a mismatch on /debug.
bool inTinySet(char c);
bool allInTinySet(const char *text);

// Pixel width of `chars` tiny glyphs at `scale`.
int tinyTextWidth(size_t chars, int scale);
// The large-text rule: the biggest tiny-font scale from kTinyScaleMax down to
// kTinyScaleMin at which `chars` glyphs fit maxWidthPx and maxHeightPx.
// 0 when even the smallest does not fit.
int tinyScaleToFit(size_t chars, int maxWidthPx, int maxHeightPx);

// Where to break `text` (single spaces, as foldText leaves it) so that it fits
// two lines of at most maxChars characters: the number of characters on the
// first line. The second line starts after the space at that position. Breaks
// at the last space that leaves both lines short enough, else in mid-word.
// Returns the whole length when the text fits on one line.
size_t twoLineBreak(const char *text, size_t maxChars);

// "42S", "41M", "1H 12M", "3D 4H".
void formatDuration(uint32_t seconds, char *out, size_t cap);

// Appends to a fixed buffer; never overruns, remembers truncation.
class TextBuf {
 public:
  TextBuf(char *buffer, size_t cap);

  void add(const char *text);
  void addChar(char c);
#if defined(__GNUC__)
  void addf(const char *format, ...) __attribute__((format(printf, 2, 3)));
#else
  void addf(const char *format, ...);
#endif
  // Adds a quoted JSON string. Bytes above 0x7E (the reader's 8-bit
  // encoding) and control characters are written as \u00XX.
  void addJsonString(const char *text);

  const char *c_str() const { return buffer_; }
  size_t length() const { return length_; }
  bool truncated() const { return truncated_; }

 private:
  char *buffer_;
  size_t cap_;
  size_t length_ = 0;
  bool truncated_ = false;
};

}  // namespace lab::pager
