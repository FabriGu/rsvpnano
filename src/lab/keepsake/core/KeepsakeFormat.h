#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

// What Keepsakes writes to and reads from the SD card, as plain functions over
// character buffers so the host tests cover every byte of it.
//
//   /keepsakes/index.tsv   one keep per line, the source of truth:
//                          epoch<TAB>bookPath<TAB>title<TAB>chapter<TAB>wordIndex<TAB>percent<TAB>text
//   /keepsakes/<title>.md  the same keeps as Markdown, regenerated from the index
//   /keepsakes/quotes.txt  optional, user supplied: one quote per line,
//                          optional " -- source" at the end
namespace lab::keepsake {

struct KeepRecord {
  uint32_t epoch = 0;       // seconds since 1970 UTC; 0 when the clock was not set
  char bookPath[kMaxPathBytes] = {};
  char title[kMaxTitleBytes] = {};    // book title, or the source of an imported quote
  char chapter[kMaxChapterBytes] = {};
  uint32_t wordIndex = 0;   // first word of the text in the book
  uint8_t percent = 0;
  char text[kMaxTextBytes] = {};
  bool imported = false;    // from quotes.txt: read-only, no book to open
};

// Copies `in` without tabs, newlines or other control characters (each run
// becomes one space), trimmed, cut at a UTF-8 character boundary to fit.
// Returns the length written; always NUL-terminates when outSize > 0.
size_t sanitizeField(const char *in, char *out, size_t outSize);

// One index line including its newline. Fields are sanitised on the way out.
// Returns the length, or 0 when it does not fit or there is no text.
size_t encodeTsvLine(const KeepRecord &record, char *out, size_t outSize);

// Parses one index line (no newline). False for anything that is not exactly
// seven fields with numeric epoch, word index and percent and a non-empty
// text: a half-written or damaged line is skipped, never shown as garbage.
bool parseTsvLine(const char *line, size_t length, KeepRecord &out);

// One line of quotes.txt. False for a blank line.
bool parseQuoteLine(const char *line, size_t length, KeepRecord &out);

// "# Title\n\n", written once at the top of a book's Markdown file.
size_t encodeMarkdownHeader(const char *title, char *out, size_t outSize);

// One keep as a Markdown blockquote with book, chapter, percent and (when the
// clock was set) the local date. Returns the length, or 0 when it does not fit.
size_t encodeMarkdownBlock(const KeepRecord &record, int16_t tzOffsetMinutes, char *out,
                           size_t outSize);

// File name stem for a book's Markdown file: letters, digits, space, '-' and
// '_' are kept, every other run becomes one '_'; at most kMaxFileTitleChars;
// "untitled" when nothing is left.
size_t fileTitle(const char *title, char *out, size_t outSize);

size_t countWords(const char *text);

// Copies at most maxWords words; " ..." is appended when words were dropped.
size_t limitWords(const char *text, size_t maxWords, char *out, size_t outSize);

// The first real word of a kept text (skips a leading "..."): what must be
// found at wordIndex for a jump to be trusted.
size_t firstQuoteWord(const char *text, char *out, size_t outSize);

// Text for the 5x7 UI font, which has no accented letters: each non-ASCII
// character becomes one '?' instead of one per byte.
size_t tinyLabel(const char *in, char *out, size_t outSize);

// Builds the text of a keep word by word, never overflowing and never ending
// mid-word. finish() adds the closing "..." when asked or when words were
// dropped for space.
class QuoteBuilder {
 public:
  QuoteBuilder(char *out, size_t outSize);
  void addEllipsis();          // a leading "..."; not counted as a word
  bool add(const char *word);  // false once the buffer is full
  bool add(const char *word, size_t length);
  size_t finish(bool trailingEllipsis);
  bool truncated() const { return truncated_; }
  size_t wordCount() const { return words_; }

 private:
  char *out_;
  size_t size_;
  size_t length_ = 0;
  size_t words_ = 0;
  bool truncated_ = false;
};

// Splits a file read in chunks into complete lines. A line counts only when
// its newline has been seen, so a last line cut short by a power loss is
// reported as dangling bytes and never handed out. '\r' before the newline is
// dropped. Lines longer than the buffer are skipped and counted.
class LineReader {
 public:
  // offset: where the line starts in the file. Return false to stop early.
  using LineFn = bool (*)(void *ctx, uint32_t offset, const char *line, size_t length);

  LineReader(char *buffer, size_t bufferSize);

  // Returns false when the callback asked to stop.
  bool feed(const char *data, size_t size, LineFn fn, void *ctx);

  uint32_t danglingBytes() const { return position_ - lineStart_; }
  uint32_t completeBytes() const { return lineStart_; }
  uint32_t skippedLines() const { return skipped_; }

 private:
  char *buffer_;
  size_t bufferSize_;
  size_t length_ = 0;
  bool overflow_ = false;
  uint32_t position_ = 0;   // bytes consumed so far
  uint32_t lineStart_ = 0;  // file offset of the line being assembled
  uint32_t skipped_ = 0;
};

}  // namespace lab::keepsake
