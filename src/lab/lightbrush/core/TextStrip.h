#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

// Glyph facts of the tiny font.
constexpr int kGlyphWidth = 5;
constexpr int kGlyphGap = 1;

// The picture to paint: `columns` slices of 7 cells, each an RGB565 colour
// (0 = black). Column 0 is the left of the photo, row 0 its top.
struct Strip {
  uint16_t cells[kMaxStripColumns][kStripRows] = {};
  int columns = 0;

  void clear();
  // Black for anything outside the strip.
  uint16_t at(int column, int row) const {
    return column >= 0 && column < columns && row >= 0 && row < kStripRows ? cells[column][row] : 0;
  }
};

// Looks up a 5 x 7 glyph: rows[r] bit 4 is the left pixel. False means the
// character is not in the font and `rows` holds the substitute to draw. The
// mode passes DisplayManager::tinyGlyphRows, which keeps this file Arduino-free.
using GlyphFn = bool (*)(char c, uint8_t rows[kStripRows]);

// Columns a text of `length` characters needs: 5 per glyph plus a 1 column gap.
constexpr int textColumns(size_t length) {
  return length == 0 ? 0 : static_cast<int>(length) * (kGlyphWidth + kGlyphGap) - kGlyphGap;
}
static_assert(textColumns(kMaxTextChars) <= kMaxStripColumns, "the longest text must fit the strip");

// Copies `in` to `out` ready to paint: upper case, control characters become
// spaces, leading and trailing spaces dropped, at most kMaxTextChars. `out`
// needs kMaxTextChars + 1 bytes. Returns the new length (0 for blank input).
size_t normalizeText(const char *in, char *out, size_t outSize);

// Draws `text` (normalized first) into `out` in `color`. Returns the number of
// characters drawn; 0 leaves an empty strip (no text, or no glyph function).
size_t rasterizeText(const char *text, GlyphFn glyphs, uint16_t color, Strip &out);

}  // namespace lab::lightbrush
