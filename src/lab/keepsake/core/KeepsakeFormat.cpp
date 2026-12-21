#include "lab/keepsake/core/KeepsakeFormat.h"

#include <cstring>

#include "lab/core/ClockMath.h"
#include "lab/core/TinyText.h"
#include "lab/keepsake/core/StorageText.h"

namespace lab::keepsake {

namespace {

constexpr char kSourceSeparator[] = " -- ";
constexpr size_t kSourceSeparatorLength = 4;
constexpr size_t kTsvFieldCount = 7;
constexpr size_t kDateBytes = 24;

// Tab, line breaks and the like. Not the letters the storage encoding keeps
// below 0x20: dropping those would cut words and break the jump check.
bool isControl(unsigned char c) { return (c < 0x20 && !isStorageLetterByte(c)) || c == 0x7F; }

size_t sanitizeSpan(const char *in, size_t length, char *out, size_t outSize, bool *cut = nullptr,
                    bool utf8 = false);
size_t copyPathSpan(const char *in, size_t length, char *out, size_t outSize);

// Bounded writer: remembers that it overflowed instead of writing past the end.
class Out {
 public:
  Out(char *out, size_t size) : out_(out), size_(size) {
    if (size_ > 0) {
      out_[0] = '\0';
    }
  }

  void put(char c) {
    if (length_ + 1 < size_) {
      out_[length_++] = c;
      out_[length_] = '\0';
    } else {
      overflow_ = true;
    }
  }
  void put(const char *text) {
    for (; *text != '\0'; ++text) {
      put(*text);
    }
  }
  void putUint(uint32_t value) {
    char digits[10];
    size_t count = 0;
    do {
      digits[count++] = static_cast<char>('0' + value % 10);
      value /= 10;
    } while (value > 0);
    while (count > 0) {
      put(digits[--count]);
    }
  }
  // A sanitised field. Unlike sanitizeField alone, running out of room is an
  // overflow, not a silent cut. `utf8` converts from the storage encoding.
  void putField(const char *text, bool utf8 = false) {
    bool cut = false;
    const size_t written =
        sanitizeSpan(text, std::strlen(text), out_ + length_, size_ - length_, &cut, utf8);
    if (cut) {
      out_[length_] = '\0';
      overflow_ = true;
      return;
    }
    length_ += written;
  }
  // A book path, byte for byte, or nothing when it could not be parsed back.
  void putPath(const char *path) {
    const size_t length = std::strlen(path);
    if (length + 1 > size_ - length_) {
      overflow_ = true;
      return;
    }
    length_ += copyPathSpan(path, length, out_ + length_, size_ - length_);
  }

  size_t length() const { return length_; }
  bool overflow() const { return overflow_; }

 private:
  char *out_;
  size_t size_;
  size_t length_ = 0;
  bool overflow_ = false;
};

// Parses a run of decimal digits that is the whole field.
bool parseUint(const char *text, size_t length, uint32_t &value) {
  if (length == 0 || length > 10) {
    return false;
  }
  uint64_t total = 0;
  for (size_t i = 0; i < length; ++i) {
    if (text[i] < '0' || text[i] > '9') {
      return false;
    }
    total = total * 10 + static_cast<uint64_t>(text[i] - '0');
  }
  if (total > 0xFFFFFFFFull) {
    return false;
  }
  value = static_cast<uint32_t>(total);
  return true;
}

// sanitizeField over a span that is not NUL-terminated. `cutOut` reports
// whether the text had to be shortened to fit. With `utf8` each character is
// written as UTF-8 instead of its storage byte.
size_t sanitizeSpan(const char *in, size_t length, char *out, size_t outSize, bool *cutOut,
                    bool utf8) {
  if (cutOut != nullptr) {
    *cutOut = false;
  }
  if (outSize == 0) {
    if (cutOut != nullptr) {
      *cutOut = true;
    }
    return 0;
  }
  size_t written = 0;
  bool pendingSpace = false;
  bool cut = false;
  size_t i = 0;
  for (; i < length && in[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c == ' ' || isControl(c)) {
      pendingSpace = written > 0;
      continue;
    }
    const size_t bytes = utf8 ? storageUtf8Length(c) : 1;
    if (written + (pendingSpace ? 1 : 0) + bytes >= outSize) {
      cut = true;  // a character is written whole or not at all
      break;
    }
    if (pendingSpace) {
      out[written++] = ' ';
      pendingSpace = false;
    }
    if (utf8) {
      written += storageToUtf8(c, out + written);
    } else {
      out[written++] = static_cast<char>(c);
    }
  }
  if (cutOut != nullptr) {
    *cutOut = cut;
  }
  out[written] = '\0';
  return written;
}

// A path span copied byte for byte, or "" when it must not be trusted.
size_t copyPathSpan(const char *in, size_t length, char *out, size_t outSize) {
  if (outSize == 0) {
    return 0;
  }
  out[0] = '\0';
  if (length >= outSize) {
    return 0;  // a cut path would name a different file, or none
  }
  for (size_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c < 0x20 || c == 0x7F) {
      return 0;
    }
  }
  std::memcpy(out, in, length);
  out[length] = '\0';
  return length;
}

// True when a span holds anything sanitizeSpan would keep.
bool hasText(const char *in, size_t length) {
  for (size_t i = 0; i < length && in[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c != ' ' && !isControl(c)) {
      return true;
    }
  }
  return false;
}

bool isFileNameChar(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ' ||
         c == '-' || c == '_';
}

// Start of the next word at or after `text`, or the terminator.
const char *skipSpaces(const char *text) {
  while (*text == ' ') {
    ++text;
  }
  return text;
}

const char *skipWord(const char *text) {
  while (*text != '\0' && *text != ' ') {
    ++text;
  }
  return text;
}

}  // namespace

size_t sanitizeField(const char *in, char *out, size_t outSize) {
  if (in == nullptr) {
    if (outSize > 0) {
      out[0] = '\0';
    }
    return 0;
  }
  return sanitizeSpan(in, std::strlen(in), out, outSize);
}

size_t copyPath(const char *in, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  if (in == nullptr) {
    out[0] = '\0';
    return 0;
  }
  return copyPathSpan(in, std::strlen(in), out, outSize);
}

size_t encodeTsvLine(const KeepRecord &record, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  Out line(out, outSize);
  line.putUint(record.epoch);
  line.put('\t');
  line.putPath(record.bookPath);
  line.put('\t');
  line.putField(record.title);
  line.put('\t');
  line.putField(record.chapter);
  line.put('\t');
  line.putUint(record.wordIndex);
  line.put('\t');
  line.putUint(record.percent > 100 ? 100 : record.percent);
  line.put('\t');
  const size_t textStart = line.length();
  line.putField(record.text);
  const bool emptyText = line.length() == textStart;
  line.put('\n');
  if (line.overflow() || emptyText) {
    out[0] = '\0';
    return 0;
  }
  return line.length();
}

bool parseTsvLine(const char *line, size_t length, KeepRecord &out) {
  if (line == nullptr) {
    return false;
  }
  const char *fields[kTsvFieldCount];
  size_t lengths[kTsvFieldCount];
  size_t count = 0;
  size_t start = 0;
  for (size_t i = 0; i <= length; ++i) {
    if (i < length && line[i] == '\0') {
      return false;  // binary junk
    }
    if (i == length || line[i] == '\t') {
      if (count == kTsvFieldCount) {
        return false;  // too many fields: two lines run together
      }
      fields[count] = line + start;
      lengths[count] = i - start;
      ++count;
      start = i + 1;
    }
  }
  if (count != kTsvFieldCount) {
    return false;
  }

  uint32_t epoch = 0;
  uint32_t wordIndex = 0;
  uint32_t percent = 0;
  if (!parseUint(fields[0], lengths[0], epoch) || !parseUint(fields[4], lengths[4], wordIndex) ||
      !parseUint(fields[5], lengths[5], percent) || percent > 100) {
    return false;
  }

  if (!hasText(fields[6], lengths[6])) {
    return false;
  }

  // Nothing can fail from here on, so `out` is written directly (a KeepRecord
  // is too big to build on the stack first) and is untouched by a bad line.
  out.epoch = epoch;
  out.wordIndex = wordIndex;
  out.percent = static_cast<uint8_t>(percent);
  out.imported = false;
  copyPathSpan(fields[1], lengths[1], out.bookPath, sizeof(out.bookPath));
  sanitizeSpan(fields[2], lengths[2], out.title, sizeof(out.title));
  sanitizeSpan(fields[3], lengths[3], out.chapter, sizeof(out.chapter));
  sanitizeSpan(fields[6], lengths[6], out.text, sizeof(out.text));
  return true;
}

bool parseQuoteLine(const char *line, size_t length, KeepRecord &out) {
  if (line == nullptr) {
    return false;
  }
  // A UTF-8 byte-order mark, which some editors put at the top of the file.
  if (length >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
      static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
    line += 3;
    length -= 3;
  }

  // The LAST " -- " splits quote from source, so a dash inside the quote is safe.
  size_t split = length;
  for (size_t i = length; i >= kSourceSeparatorLength; --i) {
    if (std::memcmp(line + i - kSourceSeparatorLength, kSourceSeparator, kSourceSeparatorLength) == 0) {
      split = i - kSourceSeparatorLength;
      break;
    }
  }

  if (!hasText(line, length)) {
    return false;  // blank: `out` is untouched
  }

  out.epoch = 0;
  out.bookPath[0] = '\0';
  out.title[0] = '\0';
  out.chapter[0] = '\0';
  out.wordIndex = 0;
  out.percent = 0;
  out.imported = true;
  if (split < length && hasText(line, split)) {
    sanitizeSpan(line, split, out.text, sizeof(out.text));
    sanitizeSpan(line + split + kSourceSeparatorLength, length - split - kSourceSeparatorLength,
                 out.title, sizeof(out.title));
  } else {
    // No separator, or nothing before it: the whole line is the quote.
    sanitizeSpan(line, length, out.text, sizeof(out.text));
  }
  return true;
}

size_t encodeMarkdownHeader(const char *title, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  Out header(out, outSize);
  header.put("# ");
  const size_t titleStart = header.length();
  header.putField(title == nullptr ? "" : title, true);
  if (header.length() == titleStart) {
    header.put("Untitled");
  }
  header.put("\n\n");
  if (header.overflow()) {
    out[0] = '\0';
    return 0;
  }
  return header.length();
}

size_t encodeMarkdownBlock(const KeepRecord &record, int16_t tzOffsetMinutes, char *out,
                           size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  Out block(out, outSize);
  block.put("> ");
  const size_t textStart = block.length();
  block.putField(record.text, true);
  const bool emptyText = block.length() == textStart;
  block.put("\n>\n> -- ");
  if (record.title[0] != '\0') {
    block.put('*');
    block.putField(record.title, true);
    block.put("*, ");
  }
  if (record.chapter[0] != '\0') {
    const size_t chapterStart = block.length();
    block.putField(record.chapter, true);
    if (block.length() > chapterStart) {
      block.put(", ");
    }
  }
  block.putUint(record.percent > 100 ? 100 : record.percent);
  block.put('%');
  if (record.epoch >= core::kClockMinValidEpoch) {
    char date[kDateBytes];
    if (core::formatLocal(record.epoch, tzOffsetMinutes, false, date, sizeof(date)) > 0) {
      block.put(", ");
      block.put(date);
    }
  }
  block.put("\n\n");
  if (block.overflow() || emptyText) {
    out[0] = '\0';
    return 0;
  }
  return block.length();
}

size_t fileTitle(const char *title, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  const size_t limit = (outSize - 1 < kMaxFileTitleChars) ? outSize - 1 : kMaxFileTitleChars;
  size_t written = 0;
  bool anyLetter = false;
  bool lastWasFill = false;
  for (const char *c = (title == nullptr ? "" : title); *c != '\0' && written < limit; ++c) {
    const unsigned char byte = static_cast<unsigned char>(*c);
    if (isFileNameChar(byte)) {
      if (byte == ' ' && written == 0) {
        continue;  // no leading spaces
      }
      out[written++] = static_cast<char>(byte);
      anyLetter = anyLetter || (byte != ' ' && byte != '-' && byte != '_');
      lastWasFill = false;
    } else if (!lastWasFill && written > 0) {
      out[written++] = '_';
      lastWasFill = true;
    }
  }
  // FAT does not keep trailing spaces; a trailing '_' is only noise.
  while (written > 0 && (out[written - 1] == ' ' || out[written - 1] == '_')) {
    --written;
  }
  if (written == 0 || !anyLetter) {
    static constexpr char kFallback[] = "untitled";
    written = 0;
    for (const char *c = kFallback; *c != '\0' && written + 1 < outSize; ++c) {
      out[written++] = *c;
    }
  }
  out[written] = '\0';
  return written;
}

size_t countWords(const char *text) {
  if (text == nullptr) {
    return 0;
  }
  size_t count = 0;
  for (const char *c = skipSpaces(text); *c != '\0'; c = skipSpaces(skipWord(c))) {
    ++count;
  }
  return count;
}

size_t limitWords(const char *text, size_t maxWords, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  QuoteBuilder builder(out, outSize);
  bool dropped = false;
  for (const char *c = skipSpaces(text == nullptr ? "" : text); *c != '\0';) {
    const char *end = skipWord(c);
    if (builder.wordCount() == maxWords) {
      dropped = true;
      break;
    }
    if (!builder.add(c, static_cast<size_t>(end - c))) {
      break;
    }
    c = skipSpaces(end);
  }
  return builder.finish(dropped);
}

size_t firstQuoteWord(const char *text, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  out[0] = '\0';
  if (text == nullptr) {
    return 0;
  }
  const char *c = skipSpaces(text);
  if (std::strncmp(c, kEllipsis, kEllipsisLength) == 0 &&
      (c[kEllipsisLength] == ' ' || c[kEllipsisLength] == '\0')) {
    c = skipSpaces(c + kEllipsisLength);
  }
  const char *end = skipWord(c);
  const size_t length = static_cast<size_t>(end - c);
  if (length == 0 || length >= outSize) {
    return 0;  // no word, or one too long to compare: the caller skips the check
  }
  std::memcpy(out, c, length);
  out[length] = '\0';
  return length;
}

namespace {

// The ASCII a Latin-1 letter (0xC0-0xFF) is drawn as, or nullptr. The storage
// encoding keeps these bytes as Latin-1, except 0xD7 and 0xF7 (T and t with
// stroke), which fold to T.
const char *latinFold(unsigned char byte) {
  if (byte == 0xDF) return "SS";
  if (byte == 0xFF) return "Y";
  if (byte == 0xD7 || byte == 0xF7) return "T";
  if (byte >= 0xE0) {
    byte = static_cast<unsigned char>(byte - 0x20);  // lower case folds the same way
  }
  if (byte >= 0xC0 && byte <= 0xC5) return "A";
  if (byte == 0xC7) return "C";
  if (byte >= 0xC8 && byte <= 0xCB) return "E";
  if (byte >= 0xCC && byte <= 0xCF) return "I";
  if (byte == 0xD1) return "N";
  if ((byte >= 0xD2 && byte <= 0xD6) || byte == 0xD8) return "O";
  if (byte >= 0xD9 && byte <= 0xDC) return "U";
  if (byte == 0xDD) return "Y";
  return nullptr;
}

}  // namespace

size_t tinyLabel(const char *in, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  Out label(out, outSize);
  for (const char *c = (in == nullptr ? "" : in); *c != '\0'; ++c) {
    unsigned char byte = static_cast<unsigned char>(*c);
    if (byte >= 'a' && byte <= 'z') {
      byte = static_cast<unsigned char>(byte - 'a' + 'A');
    }
    const char *folded = byte >= 0xC0 ? latinFold(byte) : nullptr;
    if (folded != nullptr) {
      label.put(folded);
    } else if (isControl(byte) || byte == 0xA0) {
      label.put(' ');  // a control character, or a no-break space
    } else {
      // One byte is one character. The font draws an apostrophe; isTinyGlyph
      // rejects it only to keep it out of fixed UI strings, and book text is
      // full of them.
      const char glyph = static_cast<char>(byte);
      label.put(glyph == '\'' || core::isTinyGlyph(glyph) ? glyph : '?');
    }
  }
  return label.length();
}

size_t keptNote(const char *prefix, const char *text, size_t maxChars, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  const size_t limit = maxChars < outSize - 1 ? maxChars : outSize - 1;
  char words[kKeptNoteMaxChars + 1];
  Out note(words, (limit < kKeptNoteMaxChars ? limit : kKeptNoteMaxChars) + 1);
  note.put(prefix == nullptr ? "" : prefix);
  const size_t prefixLength = note.length();
  bool dropped = false;
  for (const char *c = skipSpaces(text == nullptr ? "" : text); *c != '\0';) {
    const char *end = skipWord(c);
    const size_t wordLength = static_cast<size_t>(end - c);
    const size_t separator = note.length() > prefixLength ? 1 : 0;
    // Unless this is the last word, room is kept for the closing " ...".
    const size_t reserve = *skipSpaces(end) == '\0' ? 0 : kEllipsisLength + 1;
    if (note.length() + separator + wordLength + reserve > limit) {
      dropped = true;
      break;
    }
    if (separator != 0) {
      note.put(' ');
    }
    for (const char *letter = c; letter < end; ++letter) {
      note.put(*letter);
    }
    c = skipSpaces(end);
  }
  if (dropped) {
    if (note.length() > prefixLength) {
      note.put(' ');
    }
    note.put(kEllipsis);  // does not fit after an over-long prefix: Out drops it
  }
  // Folding can lengthen a word (sharp s to SS): cut back to the limit.
  return tinyLabel(words, out, limit + 1);
}

// ---------------------------------------------------------------------------

QuoteBuilder::QuoteBuilder(char *out, size_t outSize) : out_(out), size_(outSize) {
  if (size_ > 0) {
    out_[0] = '\0';
  }
}

void QuoteBuilder::addEllipsis() {
  if (add(kEllipsis, kEllipsisLength)) {
    --words_;
  }
}

bool QuoteBuilder::add(const char *word) {
  return word != nullptr && add(word, std::strlen(word));
}

// Sanitises the word straight into the buffer, always leaving room for a
// closing " ...". A word that does not fit whole is not added at all.
bool QuoteBuilder::add(const char *word, size_t length) {
  if (truncated_ || word == nullptr) {
    return false;
  }
  const size_t separator = length_ > 0 ? 1 : 0;
  const size_t reserved = length_ + separator + kEllipsisLength + 1;
  if (reserved + 2 > size_) {
    truncated_ = true;
    return false;
  }
  char *at = out_ + length_ + separator;
  bool cut = false;
  const size_t written = sanitizeSpan(word, length, at, size_ - reserved, &cut);
  if (cut) {
    out_[length_] = '\0';
    truncated_ = true;
    return false;
  }
  if (written == 0) {
    out_[length_] = '\0';
    return true;  // an empty word is skipped, not an error
  }
  if (separator != 0) {
    out_[length_] = ' ';
  }
  length_ += separator + written;
  ++words_;
  return true;
}

size_t QuoteBuilder::finish(bool trailingEllipsis) {
  if ((trailingEllipsis || truncated_) && length_ > 0 && length_ + kEllipsisLength + 2 <= size_) {
    out_[length_++] = ' ';
    std::memcpy(out_ + length_, kEllipsis, kEllipsisLength);
    length_ += kEllipsisLength;
    out_[length_] = '\0';
  }
  return length_;
}

// ---------------------------------------------------------------------------

LineReader::LineReader(char *buffer, size_t bufferSize) : buffer_(buffer), bufferSize_(bufferSize) {}

bool LineReader::feed(const char *data, size_t size, LineFn fn, void *ctx) {
  for (size_t i = 0; i < size; ++i) {
    const char c = data[i];
    ++position_;
    if (c != '\n') {
      if (length_ + 1 < bufferSize_) {
        buffer_[length_++] = c;
      } else {
        overflow_ = true;
      }
      continue;
    }

    if (!emit(fn, ctx)) {
      return false;
    }
  }
  return true;
}

bool LineReader::flush(LineFn fn, void *ctx) {
  if (position_ == lineStart_) {
    return true;  // the file ended with a newline: nothing is waiting
  }
  return emit(fn, ctx);
}

// Hands out the line assembled so far and starts the next one.
bool LineReader::emit(LineFn fn, void *ctx) {
  const uint32_t offset = lineStart_;
  const bool tooLong = overflow_;
  size_t length = length_;
  lineStart_ = position_;
  length_ = 0;
  overflow_ = false;
  if (tooLong) {
    ++skipped_;
    return true;
  }
  if (length > 0 && buffer_[length - 1] == '\r') {
    --length;
  }
  buffer_[length] = '\0';
  return fn == nullptr || fn(ctx, offset, buffer_, length);
}

}  // namespace lab::keepsake
