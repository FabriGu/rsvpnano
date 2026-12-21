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
// The large-text rule: the biggest tiny-font scale from maxScale down to
// minScale at which `chars` glyphs fit maxWidthPx and maxHeightPx.
// 0 when even the smallest does not fit.
int tinyScaleToFit(size_t chars, int maxWidthPx, int maxHeightPx, int minScale = kTinyScaleMin,
                   int maxScale = kTinyScaleMax);
// How many tiny glyphs fit maxWidthPx at `scale`.
size_t tinyCharsPerLine(int maxWidthPx, int scale);

// How a message sits on its card, measured in the tiny font across the body
// (kLargeTextMaxWidthPx x kBodyHeightPx). Tried in order:
//  1. the whole text on one line, scale 17 down to 6;
//  2. the whole text on two lines (twoLineBreak, at a space), scale 8, 7, 6;
//  3. two lines at scale 6 holding as many whole words as fit (a first word
//     longer than a line is cut and counts as shown).
// Line one is text[0 .. line1Len); line two is text[line2Start .. +line2Len).
struct CardLayout {
  int scale = 0;
  size_t line1Len = 0;
  size_t line2Start = 0;
  size_t line2Len = 0;  // 0: one line
  size_t wordsShown = 0;
  bool whole = false;   // every character is on the card
};
CardLayout cardLayout(const char *text);
// The whole message fits its card: a tap clears it, there is nothing to replay.
bool isStaticMessage(const char *text);

// The optimal recognition point: the index in `word` of the letter the eye
// should land on, mirroring the reader (DisplayManager orpOrdinalForLength):
// with n word characters (ASCII letters and digits, Latin-1 letters), the
// ordinal is 0 for n <= 1, 1 for n <= 5, 2 for n <= 9, 3 for n <= 13, else 4,
// counted over word characters only. 0 for an empty word or one with none.
size_t orpIndex(const char *word);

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
