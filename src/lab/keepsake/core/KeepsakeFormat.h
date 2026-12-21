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
//
// Encoding. Title, chapter and text are in the reader's one-byte-per-character
// storage encoding (core/StorageText.h) in RAM and in index.tsv, which only
// the device reads. The Markdown export is written as UTF-8. quotes.txt is
// UTF-8 on the card; KeepsakeStore converts each line to the storage encoding
// before parseQuoteLine sees it. The book path is not text: it is the card's
// own file name and is kept byte for byte.
namespace lab::keepsake {

// The one ellipsis: a cut quote, a cut label, a trimmed sentence end.
constexpr char kEllipsis[] = "...";
constexpr size_t kEllipsisLength = sizeof(kEllipsis) - 1;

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
// becomes one space), trimmed, cut to fit. The letters the storage encoding
// keeps below 0x20 are letters, not control characters, and stay.
// Returns the length written; always NUL-terminates when outSize > 0.
size_t sanitizeField(const char *in, char *out, size_t outSize);

// A book path identifies a file: it is copied byte for byte or not at all,
// because the jump looks the book up by exactly this string. Returns 0 and
// writes "" when the path does not fit or holds a tab, a line break or any
// other control character (none of which a FAT name can contain); the keep is
// then stored without a book and its card says so.
size_t copyPath(const char *in, char *out, size_t outSize);

// One index line including its newline. Fields are sanitised on the way out.
// Returns the length, or 0 when it does not fit or there is no text.
size_t encodeTsvLine(const KeepRecord &record, char *out, size_t outSize);

// Parses one index line (no newline). False for anything that is not exactly
// seven fields with numeric epoch, word index and percent and a non-empty
// text: a half-written or damaged line is skipped, never shown as garbage.
bool parseTsvLine(const char *line, size_t length, KeepRecord &out);

// One line of quotes.txt, already in the storage encoding. False for a blank line.
bool parseQuoteLine(const char *line, size_t length, KeepRecord &out);

// "# Title\n\n" in UTF-8, written once at the top of a book's Markdown file.
size_t encodeMarkdownHeader(const char *title, char *out, size_t outSize);

// One keep as a Markdown blockquote with book, chapter, percent and (when the
// clock was set) the local date, in UTF-8. Returns the length, or 0 when it
// does not fit (kMaxMarkdownBytes always does).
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

// Text for the 5x7 UI font: upper case, Latin-1 accented letters folded to
// ASCII (A-acute to A, c-cedilla to C, sharp s to SS ...), control characters
// to a space, and every other character the font lacks (other letters of the
// storage encoding, = @ [ ] | $ ^ ~ { } \ and the like) to one '?'. The
// apostrophe stays: the font has it (only fixed UI strings avoid it).
size_t tinyLabel(const char *in, char *out, size_t outSize);

// A reader footer note that names a kept sentence by its first words, for when
// nothing replays: `prefix` + as many whole words of `text` as fit in
// maxChars, then "..." if words were left out, folded by tinyLabel(). Returns
// the length.
size_t keptNote(const char *prefix, const char *text, size_t maxChars, char *out, size_t outSize);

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
// reported as dangling bytes and never handed out, unless the caller asks for
// it with flush() (a hand-edited file often has no final newline). '\r'
// before the newline is dropped. Lines longer than the buffer are skipped and
// counted.
class LineReader {
 public:
  // offset: where the line starts in the file. Return false to stop early.
  using LineFn = bool (*)(void *ctx, uint32_t offset, const char *line, size_t length);

  LineReader(char *buffer, size_t bufferSize);

  // Returns false when the callback asked to stop.
  bool feed(const char *data, size_t size, LineFn fn, void *ctx);

  // End of file: hands out the last line although it has no newline. Only for
  // files a person writes (quotes.txt). Never for index.tsv, where a line
  // without its newline is a write that power loss cut short.
  bool flush(LineFn fn, void *ctx);

  uint32_t danglingBytes() const { return position_ - lineStart_; }
  uint32_t completeBytes() const { return lineStart_; }
  uint32_t skippedLines() const { return skipped_; }

 private:
  bool emit(LineFn fn, void *ctx);

  char *buffer_;
  size_t bufferSize_;
  size_t length_ = 0;
  bool overflow_ = false;
  uint32_t position_ = 0;   // bytes consumed so far
  uint32_t lineStart_ = 0;  // file offset of the line being assembled
  uint32_t skipped_ = 0;
};

}  // namespace lab::keepsake
