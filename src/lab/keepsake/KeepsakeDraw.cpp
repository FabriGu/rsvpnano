#include "lab/keepsake/KeepsakeDraw.h"

#include <cstring>

#include "lab/keepsake/core/KeepsakeFormat.h"

namespace lab::keepsake {

namespace {

constexpr char kEllipsisTail[] = " ...";

String lineText(const char *text, size_t length) {
  char buffer[kCardLineMaxBytes + 8];
  const size_t copied = length < kCardLineMaxBytes ? length : kCardLineMaxBytes;
  std::memcpy(buffer, text, copied);
  buffer[copied] = '\0';
  return String(buffer);
}

int measureSerif(void *ctx, const char *text, size_t length, uint8_t scalePercent) {
  return static_cast<DisplayManager *>(ctx)->canvasSerifTextWidth(lineText(text, length), scalePercent);
}

}  // namespace

QuoteBlock measureQuote(DisplayManager &display, const char *text, int maxWidthPx) {
  QuoteBlock block;
  block.layout = layoutCard(text, maxWidthPx, measureSerif, &display);
  block.lineHeight = display.canvasSerifLineHeight(block.layout.scalePercent);
  const int lines = block.layout.lineCount;
  block.height = lines == 0 ? 0 : lines * block.lineHeight + (lines - 1) * kQuoteLineGapPx;
  return block;
}

void drawQuote(DisplayManager &display, const char *text, const QuoteBlock &block, int centerX,
               int top, uint16_t color) {
  const CardLayout &layout = block.layout;
  for (uint8_t i = 0; i < layout.lineCount; ++i) {
    String line = lineText(text + layout.lines[i].start, layout.lines[i].length);
    if (layout.truncated && i + 1 == layout.lineCount) {
      line += kEllipsisTail;
    }
    const int width = display.canvasSerifTextWidth(line, layout.scalePercent);
    display.canvasSerifText(line, centerX - width / 2, top + i * (block.lineHeight + kQuoteLineGapPx),
                            color, layout.scalePercent);
  }
}

String fitTiny(const char *text, int maxWidthPx, int scale) {
  char label[160];
  tinyLabel(text, label, sizeof(label));
  String fitted(label);
  const int advance = kTinyAdvancePx * scale;
  const int maxChars = advance > 0 ? (maxWidthPx + scale) / advance : 0;
  if (maxChars <= 0) {
    return String();
  }
  if (static_cast<int>(fitted.length()) > maxChars) {
    fitted = maxChars > 3 ? fitted.substring(0, maxChars - 3) + "..." : fitted.substring(0, maxChars);
  }
  return fitted;
}

}  // namespace lab::keepsake
