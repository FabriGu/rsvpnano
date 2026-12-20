#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/keepsake/core/CardLayout.h"

// Quote drawing shared by the deck and the Quotes standby face.
namespace lab::keepsake {

constexpr int kQuoteLineGapPx = 4;
constexpr int kTinyScale = 2;           // the UI size of the 5x7 font
constexpr int kTinyAdvancePx = 6;       // per character, per unit of scale
constexpr int kTinyHeightPx = 7;

struct QuoteBlock {
  CardLayout layout;
  int lineHeight = 0;
  int height = 0;  // all lines including the gaps between them
};

// Lays a quote out in the reader serif: the largest card scale that fits
// three lines of maxWidthPx.
QuoteBlock measureQuote(DisplayManager &display, const char *text, int maxWidthPx);

// Draws the block with each line centred on centerX, starting at `top`.
void drawQuote(DisplayManager &display, const char *text, const QuoteBlock &block, int centerX,
               int top, uint16_t color);

// Text for the 5x7 font cut to maxWidthPx, ending in "..." when cut.
String fitTiny(const char *text, int maxWidthPx, int scale);

}  // namespace lab::keepsake
