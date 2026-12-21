#pragma once

#include <cstdint>

#include "lab/lightbrush/core/PaintPlan.h"
#include "lab/lightbrush/core/TextStrip.h"

// Procedural strips and the colours they use.
namespace lab::lightbrush {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}
constexpr uint16_t kBlack = 0x0000;  // panel off
constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kTestCardTop = rgb565(255, 0, 0);
constexpr uint16_t kTestCardStart = rgb565(255, 255, 0);
constexpr uint16_t kTestCardMid = rgb565(0, 96, 255);
constexpr uint16_t kTestCardBase = rgb565(0, 255, 0);

// RAINBOW and COMET: 60 degrees at Width Normal, 90 at Wide (kSweepDegMax).
constexpr int kPatternColumns = 60;
constexpr int kTestCardColumns = 61;      // ticks on 0, 10, ... 60
constexpr int kTestCardTickEvery = 10;
constexpr int kTestCardStartColumns = 3;  // solid block that marks the left of the photo
constexpr int kCometHeadColumns = 6;
static_assert(kPatternColumns <= kMaxStripColumns, "patterns must fit the strip");
static_assert(sweepDegFor(kPatternColumns, false) < sweepDegFor(kPatternColumns, true),
              "Width must change the pattern swing");

// Fully saturated colour for a hue in degrees (any value; wraps).
uint16_t hueColor(float hueDeg);
// `color` at brightness 0..1.
uint16_t scaleColor(uint16_t color, float brightness);

// Gives every lit cell the hue of its column (the "Rainbow" colour setting).
void colorByColumn(Strip &strip);

// RAINBOW: every cell lit, hue running across the strip.
void makeRainbow(Strip &out, int columns = kPatternColumns);

// COMET: a bright head in the last columns and a tail behind it that fades,
// narrows and breaks up toward column 0. The same seed gives the same comet.
void makeComet(Strip &out, uint32_t seed, int columns = kPatternColumns);

// TEST CARD, for the first camera session:
//   row 0      red on every column: the TOP marker (it must be the upper edge)
//   row 3      a solid blue line
//   row 6      green on even columns only: shows single-column resolution
//   columns 0..kTestCardStartColumns-1   a yellow block: it must be at the
//              LEFT of the photo, so a mirrored picture is obvious
//   every 10th column   a white tick: these must be evenly spaced in the photo
void makeTestCard(Strip &out, int columns = kTestCardColumns);

// The strip a source paints. text, rainbow and glyphs matter to Source::Text
// only (white, or rainbow by column); seed to Source::Comet only.
void buildStrip(Source source, const char *text, bool rainbow, GlyphFn glyphs, uint32_t seed, Strip &out);

}  // namespace lab::lightbrush
