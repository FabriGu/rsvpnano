#pragma once

#include <cstdint>

#include "lab/rainstick/core/SandSim.h"

namespace lab::rainstick {

// Colours as the caller's display wants them (the firmware passes panel-order
// RGB565 from DisplayManager::toPanel; the host test passes plain RGB565).
struct SandPalette {
  uint16_t background = 0;
  uint16_t solid = 0;                // tube walls and pegs
  uint16_t grain[kGrainShades] = {};
  uint16_t flash = 0;                // a grain that just struck something
  uint16_t dam = 0;                  // empty cells under the finger dam
};

constexpr int kScreenWidthPx = kCols * kCellPx;   // 640
constexpr int kScreenHeightPx = kRows * kCellPx;  // 172

// Fills out[i] with the pixel at (x, yStart + i) for i in 0..count-1: the
// DisplayManager::ColumnFn contract. Reads the grid only, never a frame
// buffer. Pixels outside the screen, or with nothing attached, are background.
void rasterColumn(const SandSim &sim, const SandPalette &palette, int x, int yStart, int count,
                  uint16_t *out);

}  // namespace lab::rainstick
