#pragma once

#include <cstdint>

#include "lab/rainstick/core/SandSim.h"

namespace lab::rainstick {

constexpr int kGlowTiers = 3;  // brightest first

// Colours as the caller's display wants them (the firmware passes panel-order
// RGB565 from DisplayManager::toPanel; the host test passes plain RGB565).
struct SandPalette {
  uint16_t background = 0;
  uint16_t wall = 0;                       // tube walls (and the timer neck)
  uint16_t peg = 0;                        // an unlit peg, below the grains
  uint16_t pegGlow[kGlowTiers] = {};       // a struck peg as it fades
  uint16_t grainRest[kGrainShades] = {};
  uint16_t grainMoving = 0;                // a grain that moved at its last update
  uint16_t dam = 0;                        // empty cells under the finger dam
};

// Glow 170..255 is tier 0, 85..169 tier 1, 1..84 tier 2. A peg at tier 0 or 1
// also lights its four empty neighbours one tier dimmer, so it reads as a
// 6 x 6 px plus.
constexpr int glowTier(uint8_t glow) { return glow >= 170 ? 0 : (glow >= 85 ? 1 : 2); }
constexpr uint8_t kBloomMinGlow = 85;

constexpr int kScreenWidthPx = kCols * kCellPx;   // 640
constexpr int kScreenHeightPx = kRows * kCellPx;  // 172

// Fills out[i] with the pixel at (x, yStart + i) for i in 0..count-1: the
// DisplayManager::ColumnFn contract. Reads the grid only, never a frame
// buffer. Pixels outside the screen, or with nothing attached, are background.
void rasterColumn(const SandSim &sim, const SandPalette &palette, int x, int yStart, int count,
                  uint16_t *out);

}  // namespace lab::rainstick
