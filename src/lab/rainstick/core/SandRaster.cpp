#include "lab/rainstick/core/SandRaster.h"

namespace lab::rainstick {

void rasterColumn(const SandSim &sim, const SandPalette &palette, int x, int yStart, int count,
                  uint16_t *out) {
  if (out == nullptr || count <= 0) {
    return;
  }
  if (!sim.attached() || x < 0 || x >= kScreenWidthPx) {
    for (int i = 0; i < count; ++i) {
      out[i] = palette.background;
    }
    return;
  }

  const int cellX = x / kCellPx;
  const uint8_t *column = sim.column(cellX);

  // The dam is a disc: in this column it covers rows damY +/- reach.
  int damFirst = 1;
  int damLast = 0;  // empty range
  if (sim.damActive()) {
    const int dx = cellX - sim.damX();
    const int left = kDamRadiusCells * kDamRadiusCells - dx * dx;
    if (left >= 0) {
      int reach = 0;
      while ((reach + 1) * (reach + 1) <= left) {
        ++reach;
      }
      damFirst = sim.damY() - reach;
      damLast = sim.damY() + reach;
    }
  }

  int lastCellY = -1;
  uint16_t color = palette.background;
  for (int i = 0; i < count; ++i) {
    const int y = yStart + i;
    if (y < 0 || y >= kScreenHeightPx) {
      out[i] = palette.background;
      continue;
    }
    const int cellY = y / kCellPx;
    if (cellY != lastCellY) {
      lastCellY = cellY;
      const uint8_t cell = column[cellY];
      const uint8_t type = cell & kCellTypeMask;
      if (type >= kCellGrainFirst && type < kCellGrainFirst + kGrainShades) {
        color = (cell & kCellFlashBit) != 0 ? palette.flash : palette.grain[type - kCellGrainFirst];
      } else if (type == kCellSolid) {
        color = palette.solid;
      } else if (cellY >= damFirst && cellY <= damLast) {
        color = palette.dam;
      } else {
        color = palette.background;
      }
    }
    out[i] = color;
  }
}

}  // namespace lab::rainstick
