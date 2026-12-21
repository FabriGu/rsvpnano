#include "lab/rainstick/core/SandRaster.h"

namespace lab::rainstick {

namespace {

// The bloom tier of an empty cell next to a lit peg, or -1. Pegs sit only on
// columns that are multiples of kPegSpacingX, so most columns check nothing.
int bloomTier(const SandSim &sim, int x, int y) {
  if (!sim.glowing()) {
    return -1;
  }
  uint8_t glow = 0;
  const auto take = [&glow](uint8_t g) { glow = g > glow ? g : glow; };
  if (x % kPegSpacingX == 0) {
    take(sim.pegGlow(x, y - 1));
    take(sim.pegGlow(x, y + 1));
  }
  if ((x + 1) % kPegSpacingX == 0) {
    take(sim.pegGlow(x + 1, y));
  }
  if (x > 0 && (x - 1) % kPegSpacingX == 0) {
    take(sim.pegGlow(x - 1, y));
  }
  if (glow < kBloomMinGlow) {
    return -1;
  }
  const int tier = glowTier(glow) + 1;
  return tier < kGlowTiers ? tier : kGlowTiers - 1;
}

}  // namespace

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
        color = (cell & kCellMovingBit) != 0 ? palette.grainMoving : palette.grainRest[type - kCellGrainFirst];
      } else if (type == kCellSolid) {
        const bool wall = cellY == 0 || cellY == kRows - 1 || (sim.neckActive() && cellX == kNeckCol);
        const uint8_t glow = wall ? 0 : sim.pegGlow(cellX, cellY);
        color = wall ? palette.wall : (glow > 0 ? palette.pegGlow[glowTier(glow)] : palette.peg);
      } else if (cellY >= damFirst && cellY <= damLast) {
        color = palette.dam;
      } else {
        const int tier = bloomTier(sim, cellX, cellY);
        color = tier >= 0 ? palette.pegGlow[tier] : palette.background;
      }
    }
    out[i] = color;
  }
}

}  // namespace lab::rainstick
