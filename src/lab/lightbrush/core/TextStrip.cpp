#include "lab/lightbrush/core/TextStrip.h"

#include <cstring>

namespace lab::lightbrush {

void Strip::clear() {
  std::memset(cells, 0, sizeof(cells));
  columns = 0;
}

size_t normaliseText(const char *in, char *out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return 0;
  }
  out[0] = '\0';
  if (in == nullptr) {
    return 0;
  }

  while (*in != '\0' && static_cast<unsigned char>(*in) <= ' ') {
    ++in;  // leading spaces and control characters
  }
  const size_t limit = outSize - 1 < static_cast<size_t>(kMaxTextChars) ? outSize - 1
                                                                        : static_cast<size_t>(kMaxTextChars);
  size_t length = 0;
  for (; *in != '\0' && length < limit; ++in) {
    char c = *in;
    if (static_cast<unsigned char>(c) < ' ') {
      c = ' ';
    } else if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
    out[length++] = c;
  }
  while (length > 0 && out[length - 1] == ' ') {
    --length;  // also drops a space left at the clamp point
  }
  out[length] = '\0';
  return length;
}

size_t rasteriseText(const char *text, GlyphFn glyphs, uint16_t color, Strip &out) {
  out.clear();
  if (glyphs == nullptr) {
    return 0;
  }
  char clean[kMaxTextChars + 1];
  const size_t length = normaliseText(text, clean, sizeof(clean));
  if (length == 0) {
    return 0;
  }

  out.columns = textColumns(length);
  for (size_t i = 0; i < length; ++i) {
    uint8_t rows[kStripRows] = {};
    glyphs(clean[i], rows);  // an unknown character still gets its substitute
    const int origin = static_cast<int>(i) * (kGlyphWidth + kGlyphGap);
    for (int row = 0; row < kStripRows; ++row) {
      for (int col = 0; col < kGlyphWidth; ++col) {
        if ((rows[row] & (1u << (kGlyphWidth - 1 - col))) != 0) {
          out.cells[origin + col][row] = color;
        }
      }
    }
  }
  return length;
}

}  // namespace lab::lightbrush
