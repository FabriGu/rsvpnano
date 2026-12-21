#include "lab/pager/core/PagerText.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "lab/pager/core/WordPacer.h"

namespace lab::pager {

namespace {

constexpr uint32_t kInvalidCodepoint = 0xFFFDu;

bool isContinuation(unsigned char byte) { return (byte & 0xC0u) == 0x80u; }

// Decodes one code point and advances `cursor`. Never reads past the
// terminator: each continuation byte is checked (and so known to be non-zero)
// before the next one is looked at.
uint32_t nextCodepoint(const unsigned char *&cursor) {
  const unsigned char lead = *cursor++;
  if (lead < 0x80u) {
    return lead;
  }
  int extra = 0;
  uint32_t codepoint = 0;
  uint32_t minimum = 0;
  if ((lead & 0xE0u) == 0xC0u) {
    extra = 1;
    codepoint = lead & 0x1Fu;
    minimum = 0x80u;
  } else if ((lead & 0xF0u) == 0xE0u) {
    extra = 2;
    codepoint = lead & 0x0Fu;
    minimum = 0x800u;
  } else if ((lead & 0xF8u) == 0xF0u) {
    extra = 3;
    codepoint = lead & 0x07u;
    minimum = 0x10000u;
  } else {
    return kInvalidCodepoint;
  }
  for (int i = 0; i < extra; ++i) {
    if (!isContinuation(*cursor)) {
      return kInvalidCodepoint;  // truncated or broken sequence; resume at this byte
    }
    codepoint = (codepoint << 6) | (*cursor++ & 0x3Fu);
  }
  if (codepoint < minimum || codepoint > 0x10FFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
    return kInvalidCodepoint;  // overlong or not a character
  }
  return codepoint;
}

enum class Fold : uint8_t { Byte, Space, Drop, Ellipsis, Unknown };

// Punctuation that word processors and chat apps substitute for ASCII.
Fold foldTypography(uint32_t codepoint, char &byte) {
  switch (codepoint) {
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0x02BC:
      byte = '\'';
      return Fold::Byte;
    case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033:
      byte = '"';
      return Fold::Byte;
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212:
      byte = '-';
      return Fold::Byte;
    case 0x2022: case 0x00B7: case 0x2217:
      byte = '*';
      return Fold::Byte;
    case 0x2039:
      byte = '<';
      return Fold::Byte;
    case 0x203A:
      byte = '>';
      return Fold::Byte;
    case 0x2044:
      byte = '/';
      return Fold::Byte;
    case 0x2026:
      return Fold::Ellipsis;
    case 0x00A0: case 0x1680: case 0x2028: case 0x2029: case 0x202F: case 0x205F: case 0x3000:
      return Fold::Space;
    case 0x00AD: case 0x200B: case 0x200C: case 0x200D: case 0x2060: case 0xFEFF:
      return Fold::Drop;
    default:
      break;
  }
  if (codepoint >= 0x2000u && codepoint <= 0x200Au) {
    return Fold::Space;
  }
  if (codepoint >= 0xFE00u && codepoint <= 0xFE0Fu) {
    return Fold::Drop;  // variation selectors, so an emoji is one '?', not two
  }
  return Fold::Unknown;
}

// Without a firmware map: the Latin-1 letters the reader fonts keep in place.
bool defaultMap(uint32_t codepoint, uint8_t &byte) {
  if (codepoint >= 0xC0u && codepoint <= 0xFFu && codepoint != 0xD7u && codepoint != 0xF7u) {
    byte = static_cast<uint8_t>(codepoint);
    return true;
  }
  return false;
}

// Collects output with single spaces between words and none at the ends.
class FoldWriter {
 public:
  FoldWriter(char *out, size_t limit) : out_(out), limit_(limit) {}

  bool full() const { return full_; }
  size_t length() const { return length_; }

  void space() {
    if (length_ > 0) {
      pendingSpace_ = true;
    }
    lastUnknown_ = false;
  }

  void put(char c, bool unknown = false) {
    if (full_ || (unknown && lastUnknown_ && !pendingSpace_)) {
      return;  // a run of undrawable characters is one '?'
    }
    const size_t needed = pendingSpace_ ? 2 : 1;
    if (length_ + needed > limit_) {
      full_ = true;
      return;
    }
    if (pendingSpace_) {
      out_[length_++] = ' ';
      pendingSpace_ = false;
    }
    out_[length_++] = c;
    lastUnknown_ = unknown;
  }

 private:
  char *out_;
  size_t limit_;
  size_t length_ = 0;
  bool pendingSpace_ = false;
  bool lastUnknown_ = false;
  bool full_ = false;
};

}  // namespace

size_t copyText(char *out, size_t cap, const char *in) {
  if (out == nullptr || cap == 0) {
    return 0;
  }
  size_t length = 0;
  if (in != nullptr) {
    while (length + 1 < cap && in[length] != '\0') {
      out[length] = in[length];
      ++length;
    }
  }
  out[length] = '\0';
  return length;
}

size_t foldText(const char *utf8, char *out, size_t cap, size_t maxChars, CodepointMap map) {
  if (out == nullptr || cap == 0) {
    return 0;
  }
  FoldWriter writer(out, std::min(maxChars, cap - 1));
  const unsigned char *cursor = reinterpret_cast<const unsigned char *>(utf8 != nullptr ? utf8 : "");
  while (*cursor != '\0' && !writer.full()) {
    const uint32_t codepoint = nextCodepoint(cursor);
    if (codepoint < 0x20u || codepoint == 0x7Fu) {
      writer.space();
      continue;
    }
    if (codepoint == ' ') {
      writer.space();
      continue;
    }
    if (codepoint <= 0x7Eu) {
      writer.put(static_cast<char>(codepoint));
      continue;
    }
    if (codepoint < 0xA0u) {
      continue;  // C1 control characters
    }

    char folded = '?';
    switch (foldTypography(codepoint, folded)) {
      case Fold::Byte:
        writer.put(folded);
        continue;
      case Fold::Space:
        writer.space();
        continue;
      case Fold::Drop:
        continue;
      case Fold::Ellipsis:
        writer.put('.');
        writer.put('.');
        writer.put('.');
        continue;
      case Fold::Unknown:
        break;
    }

    uint8_t byte = 0;
    const bool mapped = codepoint != kInvalidCodepoint &&
                        (map != nullptr ? map(codepoint, byte) : defaultMap(codepoint, byte));
    // A mapped byte must never be a field or line separator of the log.
    if (mapped && byte != 0 && byte != '\t' && byte != '\n' && byte != '\r') {
      writer.put(static_cast<char>(byte));
    } else {
      writer.put('?', true);
    }
  }
  out[writer.length()] = '\0';
  return writer.length();
}

bool inTinySet(char c) {
  if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
    return true;
  }
  switch (c) {
    case ' ': case '!': case '"': case '#': case '%': case '&': case '\'': case '(': case ')':
    case '*': case '+': case ',': case '-': case '.': case '/': case ':': case ';': case '<':
    case '>': case '?': case '_':
      return true;
    default:
      return false;
  }
}

bool allInTinySet(const char *text) {
  if (text == nullptr) {
    return true;
  }
  for (; *text != '\0'; ++text) {
    if (!inTinySet(*text)) {
      return false;
    }
  }
  return true;
}

int tinyTextWidth(size_t chars, int scale) {
  if (chars == 0 || scale <= 0) {
    return 0;
  }
  // Same formula as DisplayManager::measureTinyTextWidth: no gap after the last glyph.
  return static_cast<int>(chars) * kTinyGlyphAdvance * scale - scale;
}

int tinyScaleToFit(size_t chars, int maxWidthPx, int maxHeightPx, int minScale, int maxScale) {
  for (int scale = maxScale; scale >= minScale && scale > 0; --scale) {
    if (tinyTextWidth(chars, scale) <= maxWidthPx && kTinyGlyphHeight * scale <= maxHeightPx) {
      return scale;
    }
  }
  return 0;
}

size_t tinyCharsPerLine(int maxWidthPx, int scale) {
  if (scale <= 0 || maxWidthPx <= 0) {
    return 0;
  }
  // n glyphs take n * 6s - s px (no gap after the last one).
  return static_cast<size_t>((maxWidthPx + scale) / (kTinyGlyphAdvance * scale));
}

namespace {

// Two lines of tiny text at `scale`, a gap of one glyph pixel between them.
bool twoLinesFitHeight(int scale) {
  return 2 * kTinyGlyphHeight * scale + scale <= kBodyHeightPx;
}

// Fills one line with whole words from text[start]; returns the characters
// used and advances `next` to the first character not shown. A first word
// longer than the line is cut to the line and counts as shown.
size_t fillLine(const char *text, size_t start, size_t maxChars, size_t &next, size_t &words) {
  size_t length = 0;
  size_t cursor = start;
  while (text[cursor] == ' ') {
    ++cursor;
  }
  next = cursor;
  while (text[cursor] != '\0') {
    size_t end = cursor;
    while (text[end] != '\0' && text[end] != ' ') {
      ++end;
    }
    const size_t word = end - cursor;
    const size_t needed = (length > 0 ? 1 : 0) + word;
    if (length + needed > maxChars) {
      if (length == 0) {
        length = maxChars;  // one word wider than the line: cut it
        ++words;
        next = end;
      }
      break;
    }
    length += needed;
    ++words;
    next = end;
    cursor = end;
    while (text[cursor] == ' ') {
      ++cursor;
    }
  }
  return length;
}

bool isWordByte(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
         (c >= 0xC0 && c != 0xD7 && c != 0xF7);
}

}  // namespace

CardLayout cardLayout(const char *text) {
  CardLayout layout;
  const size_t length = text == nullptr ? 0 : std::strlen(text);
  const size_t words = countWords(text);
  if (length == 0) {
    layout.scale = kTinyScaleMax;
    layout.whole = true;
    return layout;
  }
  const int oneLine = tinyScaleToFit(length, kLargeTextMaxWidthPx, kBodyHeightPx,
                                     kCardOneLineMinScale, kTinyScaleMax);
  if (oneLine > 0) {
    layout.scale = oneLine;
    layout.line1Len = length;
    layout.wordsShown = words;
    layout.whole = true;
    return layout;
  }
  for (int scale = kCardTwoLineMaxScale; scale >= kCardTwoLineMinScale; --scale) {
    const size_t perLine = tinyCharsPerLine(kLargeTextMaxWidthPx, scale);
    const size_t first = twoLineBreak(text, perLine);
    if (twoLinesFitHeight(scale) && first < length && text[first] == ' ' &&
        length - first - 1 <= perLine) {
      layout.scale = scale;
      layout.line1Len = first;
      layout.line2Start = first + 1;
      layout.line2Len = length - first - 1;
      layout.wordsShown = words;
      layout.whole = true;
      return layout;
    }
  }
  const size_t perLine = tinyCharsPerLine(kLargeTextMaxWidthPx, kCardTwoLineMinScale);
  layout.scale = kCardTwoLineMinScale;
  size_t next = 0;
  layout.line1Len = fillLine(text, 0, perLine, next, layout.wordsShown);
  layout.line2Start = next;
  while (text[layout.line2Start] == ' ') {
    ++layout.line2Start;
  }
  layout.line2Len = fillLine(text, layout.line2Start, perLine, next, layout.wordsShown);
  // Not whole: had both lines held everything, step 2 would have found that
  // break already (a greedy break is one twoLineBreak also accepts).
  layout.whole = false;
  return layout;
}

bool isStaticMessage(const char *text) { return cardLayout(text).whole; }

size_t orpIndex(const char *word) {
  if (word == nullptr) {
    return 0;
  }
  size_t count = 0;
  for (const char *c = word; *c != '\0'; ++c) {
    count += isWordByte(static_cast<unsigned char>(*c)) ? 1 : 0;
  }
  if (count == 0) {
    return 0;
  }
  size_t ordinal = count <= 1 ? 0 : count <= 5 ? 1 : count <= 9 ? 2 : count <= 13 ? 3 : 4;
  if (ordinal > count - 1) {
    ordinal = count - 1;
  }
  size_t seen = 0;
  for (size_t i = 0; word[i] != '\0'; ++i) {
    if (!isWordByte(static_cast<unsigned char>(word[i]))) {
      continue;
    }
    if (seen == ordinal) {
      return i;
    }
    ++seen;
  }
  return 0;
}

size_t twoLineBreak(const char *text, size_t maxChars) {
  const size_t length = text == nullptr ? 0 : std::strlen(text);
  if (length <= maxChars || maxChars == 0) {
    return length;
  }
  for (size_t first = maxChars; first > 0; --first) {
    if (text[first] == ' ' && length - (first + 1) <= maxChars) {
      return first;
    }
  }
  return maxChars;  // no usable space: fill the first line
}

void formatDuration(uint32_t seconds, char *out, size_t cap) {
  if (out == nullptr || cap == 0) {
    return;
  }
  if (seconds < 60u) {
    std::snprintf(out, cap, "%uS", static_cast<unsigned>(seconds));
  } else if (seconds < 3600u) {
    std::snprintf(out, cap, "%uM", static_cast<unsigned>(seconds / 60u));
  } else if (seconds < 86400u) {
    const unsigned hours = static_cast<unsigned>(seconds / 3600u);
    const unsigned minutes = static_cast<unsigned>((seconds % 3600u) / 60u);
    if (minutes == 0) {
      std::snprintf(out, cap, "%uH", hours);
    } else {
      std::snprintf(out, cap, "%uH %uM", hours, minutes);
    }
  } else {
    const unsigned days = static_cast<unsigned>(seconds / 86400u);
    const unsigned hours = static_cast<unsigned>((seconds % 86400u) / 3600u);
    if (hours == 0) {
      std::snprintf(out, cap, "%uD", days);
    } else {
      std::snprintf(out, cap, "%uD %uH", days, hours);
    }
  }
}

TextBuf::TextBuf(char *buffer, size_t cap) : buffer_(buffer), cap_(buffer != nullptr ? cap : 0) {
  if (cap_ > 0) {
    buffer_[0] = '\0';
  }
}

void TextBuf::addChar(char c) {
  if (length_ + 1 >= cap_) {
    truncated_ = true;
    return;
  }
  buffer_[length_++] = c;
  buffer_[length_] = '\0';
}

void TextBuf::add(const char *text) {
  if (text == nullptr) {
    return;
  }
  for (; *text != '\0'; ++text) {
    addChar(*text);
  }
}

void TextBuf::addf(const char *format, ...) {
  if (cap_ == 0 || length_ + 1 >= cap_) {
    truncated_ = true;
    return;
  }
  va_list args;
  va_start(args, format);
  const int written = std::vsnprintf(buffer_ + length_, cap_ - length_, format, args);
  va_end(args);
  if (written < 0) {
    buffer_[length_] = '\0';
    truncated_ = true;
    return;
  }
  if (static_cast<size_t>(written) >= cap_ - length_) {
    length_ = cap_ - 1;
    truncated_ = true;
    return;
  }
  length_ += static_cast<size_t>(written);
}

void TextBuf::addJsonString(const char *text) {
  addChar('"');
  for (const char *cursor = text != nullptr ? text : ""; *cursor != '\0'; ++cursor) {
    const unsigned char byte = static_cast<unsigned char>(*cursor);
    if (byte == '"' || byte == '\\') {
      addChar('\\');
      addChar(static_cast<char>(byte));
    } else if (byte < 0x20u || byte > 0x7Eu) {
      addf("\\u%04X", static_cast<unsigned>(byte));
    } else {
      addChar(static_cast<char>(byte));
    }
  }
  addChar('"');
}

}  // namespace lab::pager
