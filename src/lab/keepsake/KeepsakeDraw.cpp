#include "lab/keepsake/KeepsakeDraw.h"

#include <cstring>

#include "lab/keepsake/core/KeepsakeFormat.h"

namespace lab::keepsake {

namespace {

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

int serifLineHeight(void *ctx, uint8_t scalePercent) {
  return static_cast<DisplayManager *>(ctx)->canvasSerifLineHeight(scalePercent);
}

}  // namespace

CardLayout measureQuote(DisplayManager &display, const char *text, const CardBox &box) {
  return layoutCard(text, box, measureSerif, serifLineHeight, &display);
}

void drawQuote(DisplayManager &display, const char *text, const CardLayout &layout, int centerX,
               int top, uint16_t color) {
  for (uint8_t i = 0; i < layout.lineCount; ++i) {
    String line = lineText(text + layout.lines[i].start, layout.lines[i].length);
    if (layout.truncated && i + 1 == layout.lineCount) {
      line += ' ';
      line += kEllipsis;
    }
    const int width = display.canvasSerifTextWidth(line, layout.scalePercent);
    display.canvasSerifText(line, centerX - width / 2, top + i * (layout.lineHeight + kCardLineGapPx),
                            color, layout.scalePercent);
  }
}

String tinyString(const char *text) {
  char label[192];
  tinyLabel(text, label, sizeof(label));
  return String(label);
}

}  // namespace lab::keepsake
