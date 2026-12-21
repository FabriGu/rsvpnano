#include "lab/lightbrush/core/Patterns.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "lab/core/Rng.h"

namespace lab::lightbrush {

namespace {

constexpr int kCometCenterRow = kStripRows / 2;
constexpr float kCometHeadHalfWidth = 2.6f;    // rows either side of the centre at the head
constexpr float kCometTailHalfWidth = 0.4f;    // and at the far end of the tail
constexpr float kCometSparkleKeep = 0.9f;      // chance a tail cell next to the head is lit
constexpr float kCometSparkleFloor = 0.15f;    // and at the far end
constexpr float kCometHotHue = 50.0f;          // yellow-white near the head
constexpr float kCometColdHue = 5.0f;          // deep red at the far end
constexpr uint16_t kCometHalo = rgb565(160, 200, 255);

int clampColumns(int columns) { return std::clamp(columns, 1, kMaxStripColumns); }

float clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }

}  // namespace

uint16_t hueColor(float hueDeg) {
  float hue = std::fmod(hueDeg, 360.0f);
  if (hue < 0.0f) {
    hue += 360.0f;
  }
  const float sector = hue / 60.0f;
  const int index = static_cast<int>(sector) % 6;
  const float rise = sector - std::floor(sector);
  const auto level = [](float value) { return static_cast<uint8_t>(clamp01(value) * 255.0f + 0.5f); };
  const uint8_t up = level(rise);
  const uint8_t down = level(1.0f - rise);
  switch (index) {
    case 0: return rgb565(255, up, 0);
    case 1: return rgb565(down, 255, 0);
    case 2: return rgb565(0, 255, up);
    case 3: return rgb565(0, down, 255);
    case 4: return rgb565(up, 0, 255);
    default: return rgb565(255, 0, down);
  }
}

uint16_t scaleColor(uint16_t color, float brightness) {
  const float k = clamp01(brightness);
  const auto r = static_cast<uint16_t>(static_cast<float>((color >> 11) & 0x1F) * k + 0.5f);
  const auto g = static_cast<uint16_t>(static_cast<float>((color >> 5) & 0x3F) * k + 0.5f);
  const auto b = static_cast<uint16_t>(static_cast<float>(color & 0x1F) * k + 0.5f);
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void colorByColumn(Strip &strip) {
  for (int column = 0; column < strip.columns; ++column) {
    const uint16_t hue = hueColor(360.0f * static_cast<float>(column) / static_cast<float>(strip.columns));
    for (int row = 0; row < kStripRows; ++row) {
      if (strip.cells[column][row] != kBlack) {
        strip.cells[column][row] = hue;
      }
    }
  }
}

void makeRainbow(Strip &out, int columns) {
  out.clear();
  out.columns = clampColumns(columns);
  for (int column = 0; column < out.columns; ++column) {
    const uint16_t hue = hueColor(360.0f * static_cast<float>(column) / static_cast<float>(out.columns));
    for (int row = 0; row < kStripRows; ++row) {
      out.cells[column][row] = hue;
    }
  }
}

void makeComet(Strip &out, uint32_t seed, int columns) {
  out.clear();
  out.columns = clampColumns(columns);
  core::Rng rng(seed);
  const int headStart = out.columns > kCometHeadColumns ? out.columns - kCometHeadColumns : 0;

  // Tail: column 0 is the oldest, faintest end.
  for (int column = 0; column < headStart; ++column) {
    const float fresh = static_cast<float>(column + 1) / static_cast<float>(headStart);  // 0..1 toward the head
    const float halfWidth = kCometTailHalfWidth + (kCometHeadHalfWidth - kCometTailHalfWidth) * fresh;
    const float keep = kCometSparkleFloor + (kCometSparkleKeep - kCometSparkleFloor) * fresh;
    const uint16_t hue = hueColor(kCometColdHue + (kCometHotHue - kCometColdHue) * fresh);
    for (int row = 0; row < kStripRows; ++row) {
      const float offset = std::fabs(static_cast<float>(row - kCometCenterRow));
      // Always draw from the generator so a cell's fate does not depend on its
      // neighbours being inside the tail.
      const bool lit = rng.chance(keep);
      const float flicker = 0.6f + 0.4f * rng.unit();
      if (offset > halfWidth || !lit) {
        continue;
      }
      const float edge = 1.0f - offset / (kCometHeadHalfWidth + 1.0f);
      out.cells[column][row] = scaleColor(hue, fresh * fresh * edge * flicker);
    }
  }

  // Head: a white core with a pale halo.
  for (int column = headStart; column < out.columns; ++column) {
    for (int row = 0; row < kStripRows; ++row) {
      const int offset = std::abs(row - kCometCenterRow);
      if (offset <= 1) {
        out.cells[column][row] = kWhite;
      } else if (offset == 2) {
        out.cells[column][row] = kCometHalo;
      }
    }
  }
}

void makeTestCard(Strip &out, int columns) {
  out.clear();
  out.columns = clampColumns(columns);
  for (int column = 0; column < out.columns; ++column) {
    uint16_t *cell = out.cells[column];
    cell[kStripRows / 2] = kTestCardMid;
    if (column % 2 == 0) {
      cell[kStripRows - 1] = kTestCardBase;
    }
    if (column < kTestCardStartColumns) {
      for (int row = 1; row < kStripRows; ++row) {
        cell[row] = kTestCardStart;
      }
    }
    if (column % kTestCardTickEvery == 0) {
      for (int row = 1; row < kStripRows; ++row) {
        cell[row] = kWhite;
      }
    }
    cell[0] = kTestCardTop;
  }
}

void buildStrip(Source source, const char *text, bool rainbow, GlyphFn glyphs, uint32_t seed, Strip &out) {
  switch (source) {
    case Source::Rainbow: makeRainbow(out); return;
    case Source::Comet: makeComet(out, seed); return;
    case Source::TestCard: makeTestCard(out); return;
    case Source::Text:
    default:
      rasterizeText(text, glyphs, kWhite, out);
      if (rainbow) {
        colorByColumn(out);
      }
      return;
  }
}

}  // namespace lab::lightbrush
