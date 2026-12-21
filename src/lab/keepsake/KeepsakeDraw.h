#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/keepsake/core/CardLayout.h"

// Quote drawing shared by the deck and the Quotes standby face.
namespace lab::keepsake {

// Lays a quote out in the reader serif: the largest card scale whose block
// fits the box (core/CardLayout.h).
CardLayout measureQuote(DisplayManager &display, const char *text, const CardBox &box);

// Draws the block with each line centred on centerX, starting at `top`.
void drawQuote(DisplayManager &display, const char *text, const CardLayout &layout, int centerX,
               int top, uint16_t color);

// Text in the storage encoding, folded for the 5x7 font (tinyLabel).
String tinyString(const char *text);

}  // namespace lab::keepsake
