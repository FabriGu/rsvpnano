#pragma once

#include <cstdint>

#include "lab/lightbrush/core/TextStrip.h"

// Procedural strips and the colour helpers they share.
namespace lab::lightbrush {

// Fully saturated colour for a hue in degrees (any value; wraps).
uint16_t hueColor(float hueDeg);
// `color` at brightness 0..1.
uint16_t scaleColor(uint16_t color, float brightness);
// Rough brightness 0..255, for comparing cells.
uint8_t luma(uint16_t color);

// Gives every lit cell the hue of its column (the "Rainbow" colour setting).
void colourByColumn(Strip &strip);

// RAINBOW: every cell lit, hue running across the strip.
void makeRainbow(Strip &out, int columns = kPatternColumns);

// COMET: a bright head in the last columns and a tail behind it that fades,
// narrows and breaks up toward column 0. The same seed gives the same comet.
void makeComet(Strip &out, uint32_t seed, int columns = kPatternColumns);

// TEST CARD, for the first camera session:
//   row 0      red on every column: the TOP marker (it must be the upper edge)
//   row 3      a solid blue line
//   row 6      green on even columns only: shows single-column resolution
//   columns 0..kTestCardStartColumns-1   a yellow block: the START side, so a
//              mirrored picture is obvious
//   every 10th column   a white tick: these must be evenly spaced in the photo
void makeTestCard(Strip &out, int columns = kTestCardColumns);

}  // namespace lab::lightbrush
