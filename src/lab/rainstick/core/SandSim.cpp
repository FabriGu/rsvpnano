#include "lab/rainstick/core/SandSim.h"

#include <cmath>
#include <cstring>

namespace lab::rainstick {

namespace {

// Where in the threshold span a grain lets go: 0..255, evenly spread over ids.
uint8_t thresholdFor(uint32_t id) { return static_cast<uint8_t>((id * 2654435761u) >> 24); }

uint8_t shadeFor(uint32_t id) {
  return static_cast<uint8_t>(kCellGrainFirst + ((id * 2246822519u) >> 16) % kGrainShades);
}

// The row nearest `row` (row itself first, then one above, one below, ...)
// inside the tube for which ok(row) holds, or -1.
template <typename Ok>
int nearestRow(int row, Ok ok) {
  for (int d = 0; d < kRows; ++d) {
    if (row - d >= 1 && ok(row - d)) {
      return row - d;
    }
    if (d > 0 && row + d <= kRows - 2 && ok(row + d)) {
      return row + d;
    }
  }
  return -1;
}

constexpr int8_t kThrowDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int8_t kThrowDy[8] = {0, 1, 1, 1, 0, -1, -1, -1};

}  // namespace

void SandSim::attach(uint8_t *grid, Grain *grains) {
  grid_ = grid;
  grains_ = grains;
  if (!attached()) {
    detach();
  }
}

void SandSim::detach() {
  grid_ = nullptr;
  grains_ = nullptr;
  impactCount_ = 0;
  impactOverflow_ = 0;
  moved_ = 0;
  mobile_ = 0;
  damActive_ = false;
}

bool SandSim::pegAt(int x, int y) {
  if (x < kPegEndMarginCols || x >= kCols - kPegEndMarginCols || x % kPegSpacingX != 0) {
    return false;
  }
  const int first = kPegFirstRow + (((x / kPegSpacingX) & 1) != 0 ? kPegStaggerRows : 0);
  if (y < first || y < kPegWallGapRows + 1 || y > kRows - 2 - kPegWallGapRows) {
    return false;
  }
  return (y - first) % kPegSpacingY == 0;
}

void SandSim::reset(uint32_t seed, bool neck) {
  neck_ = neck;
  rng_.reseed(seed);
  gravity_.reset();
  stepIndex_ = 0;
  impactCount_ = 0;
  impactOverflow_ = 0;
  moved_ = 0;
  mobile_ = 0;
  damActive_ = false;
  std::memset(pegGlow_, 0, sizeof(pegGlow_));
  glowing_ = false;
  if (!attached()) {
    return;
  }

  std::memset(grid_, kCellEmpty, kGridBytes);
  for (int x = 0; x < kCols; ++x) {
    grid_[index(x, 0)] = kCellSolid;
    grid_[index(x, kRows - 1)] = kCellSolid;
    for (int y = 1; y < kRows - 1; ++y) {
      if (pegAt(x, y) || (neck && x == kNeckCol)) {
        grid_[index(x, y)] = kCellSolid;
      }
    }
  }

  // Packed column by column against the x = 0 end.
  int id = 0;
  for (int x = 0; x < kCols && id < kGrainCount; ++x) {
    for (int y = 1; y < kRows - 1 && id < kGrainCount; ++y) {
      uint8_t &cell = grid_[index(x, y)];
      if (cell != kCellEmpty) {
        continue;
      }
      Grain &grain = grains_[id];
      grain.x = static_cast<uint16_t>(x);
      grain.y = static_cast<uint8_t>(y);
      grain.run = 0;
      grain.threshold = thresholdFor(static_cast<uint32_t>(id));
      grain.flags = 0;
      cell = shadeFor(static_cast<uint32_t>(id));
      ++id;
    }
  }
}

void SandSim::emitImpact(const Grain &grain, ImpactKind kind, int struckX, int struckY) {
  if (kind == ImpactKind::Peg) {
    pegGlow_[glowSlot(struckX, struckY)] = 255;
    glowing_ = true;
  }
  if (impactCount_ >= kMaxImpactsPerStep) {
    ++impactOverflow_;
    return;
  }
  int energy = kImpactEnergyBase + static_cast<int>(grain.run) * kImpactEnergyPerRunCell;
  if (energy > 255) {
    energy = 255;
  }
  Impact &impact = impacts_[impactCount_++];
  impact.xCell = grain.x;
  impact.energy = static_cast<uint8_t>(energy);
  impact.kind = kind;
}

void SandSim::step(float inputG) {
  impactCount_ = 0;
  impactOverflow_ = 0;
  moved_ = 0;
  mobile_ = 0;
  if (!attached()) {
    return;
  }
  if (!(inputG == inputG)) {
    inputG = 0.0f;  // NaN from a bad sample: treat as level
  }
  const float g = gravity_.update(core::clampf(inputG, -kMaxInputG, kMaxInputG), kStepMs, kGravityTauMs);
  const float absG = std::fabs(g);
  const int dir = g >= 0.0f ? 1 : -1;

  // A grain's own threshold is kRestG + span * threshold / 255. It becomes
  // mobile when |g| is above it and rests again kRestHysteresisG below it,
  // but never later than kRestG: the dead zone is absolute, so a sensor
  // offset inside it can neither start the sand nor keep it creeping.
  const float span = (kFullG - kRestG) * kThresholdSpread;
  const float engageBelow = (absG - kRestG) * 255.0f / span;
  const float releaseAbove = (absG + kRestHysteresisG - kRestG) * 255.0f / span;
  const bool deadZone = absG < kRestG;

  const float moveProbability =
      kMoveProbMin + (kMoveProbMax - kMoveProbMin) * core::clampf(absG / kMoveProbFullG, 0.0f, 1.0f);
  const uint32_t moveBelow = static_cast<uint32_t>(moveProbability * 16777216.0f);  // of 2^24

  // Face erosion: zero in the dead zone, kErodeProbFullG at kFullG.
  const float erodeProbability =
      deadZone ? 0.0f : kErodeProbFullG * core::clampf((absG - kRestG) / (kFullG - kRestG), 0.0f, 1.0f);
  const uint32_t erodeBelow = static_cast<uint32_t>(erodeProbability * 16777216.0f);  // of 2^24

  // Alternate the update order so neither end of the array is favoured (and
  // so the impact cap does not always drop the same grains).
  const bool forward = (stepIndex_++ & 1u) == 0;
  for (int n = 0; n < kGrainCount; ++n) {
    Grain &grain = grains_[forward ? n : kGrainCount - 1 - n];
    uint8_t *cell = &grid_[index(grain.x, grain.y)];

    bool mobile = (grain.flags & kGrainMobile) != 0;
    const float threshold = static_cast<float>(grain.threshold);
    if (!mobile) {
      if (!deadZone && threshold < engageBelow) {
        mobile = true;
        grain.flags |= kGrainMobile;
      }
    } else if (deadZone || threshold > releaseAbove) {
      mobile = false;
      grain.flags = static_cast<uint8_t>(grain.flags & ~kGrainMobile);
    }
    const int nextX = static_cast<int>(grain.x) + dir;
    const int y = grain.y;
    // Rows 0 and kRows - 1 are solid, so y - 1 and y + 1 never leave the grid.
    const bool underDam = damActive_ && damContains(grain.x, y);

    bool rolling = mobile;
    if (mobile) {
      ++mobile_;
      grain.flags = static_cast<uint8_t>(grain.flags & ~kGrainCarried);
    } else if (deadZone) {
      grain.flags = static_cast<uint8_t>(grain.flags & ~kGrainCarried);
    } else if ((grain.flags & kGrainCarried) != 0) {
      rolling = true;
    } else if (erodeBelow != 0 && (rng_.next() >> 8) < erodeBelow &&
               (canEnter(nextX, y, underDam) || canEnter(nextX, y - 1, underDam) ||
                canEnter(nextX, y + 1, underDam))) {
      // Knocked off the open face of the pile.
      grain.flags |= kGrainCarried;
      rolling = true;
    }
    if (!rolling) {
      grain.run = 0;
      *cell = static_cast<uint8_t>(*cell & ~kCellMovingBit);
      continue;
    }

    const uint32_t random = rng_.next();
    if ((random >> 8) >= moveBelow) {
      continue;  // slower this step; still rolling
    }

    // Bit 0 picks the side tried first, bits 1..7 the lane drift; bits 8..31
    // were the speed roll above.
    const int first = (random & 1u) != 0 ? -1 : 1;
    const bool drift = ((random >> 1) & 0x7Fu) < kLaneDriftPer128;
    int targetY = -1;
    bool stoppedHard = false;  // by the tube end or by resting sand
    if (nextX < 0 || nextX >= kCols || (neck_ && nextX == kNeckCol)) {
      stoppedHard = true;  // the tube end, or the timer neck: never a peg
    } else if (drift && canEnter(nextX, y + first, underDam)) {
      targetY = y + first;
    } else if (canEnter(nextX, y, underDam)) {
      targetY = y;
    } else {
      const uint8_t ahead = grid_[index(nextX, y)];
      const uint8_t type = ahead & kCellTypeMask;
      if (type == kCellSolid) {
        // y is never a wall row, so a solid cell straight ahead is a peg.
        if (grain.run >= kMinRunCells) {
          emitImpact(grain, ImpactKind::Peg, nextX, y);
        }
      } else if (type >= kCellGrainFirst) {
        stoppedHard = (ahead & kCellMovingBit) == 0;
      }
      if (canEnter(nextX, y + first, underDam)) {
        targetY = y + first;
      } else if (canEnter(nextX, y - first, underDam)) {
        targetY = y - first;
      }
    }

    if (targetY < 0) {
      if (stoppedHard) {
        if (grain.run >= kPileRunCells) {
          emitImpact(grain, ImpactKind::Pile, nextX, y);
        }
        grain.flags = static_cast<uint8_t>(grain.flags & ~kGrainCarried);
      }
      grain.run = 0;
      *cell = static_cast<uint8_t>(*cell & ~kCellMovingBit);
      continue;
    }

    uint8_t *target = &grid_[index(nextX, targetY)];
    *target = static_cast<uint8_t>((*cell & kCellTypeMask) | kCellMovingBit);
    *cell = kCellEmpty;
    grain.x = static_cast<uint16_t>(nextX);
    grain.y = static_cast<uint8_t>(targetY);
    if (grain.run < 255) {
      ++grain.run;
    }
    ++moved_;
  }
}

int SandSim::scatter() {
  if (!attached()) {
    return 0;
  }
  int displaced = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    Grain &grain = grains_[i];
    const uint32_t random = rng_.next();
    const uint32_t direction = random >> 29;  // 0..7
    const int reach = 1 + static_cast<int>(static_cast<uint16_t>(random) % static_cast<uint32_t>(kScatterCells));  // low 16 bits

    // Fly over other grains and land on the farthest free cell within reach.
    // A wall, a peg or the tube end stops the throw; so does the dam, except
    // for a grain that starts under it and is still on its way out.
    int x = grain.x;
    int y = grain.y;
    bool underDam = damActive_ && damContains(x, y);
    int landX = -1;
    int landY = -1;
    for (int hop = 0; hop < reach; ++hop) {
      x += kThrowDx[direction];
      y += kThrowDy[direction];
      // Rows 0 and kRows - 1 are solid, so y stops there before leaving the grid.
      if (x < 0 || x >= kCols) {
        break;
      }
      const uint8_t type = grid_[index(x, y)] & kCellTypeMask;
      if (type == kCellSolid) {
        break;
      }
      const bool inDam = damActive_ && damContains(x, y);
      if (inDam && !underDam) {
        break;
      }
      underDam = inDam;
      if (type == kCellEmpty) {
        landX = x;
        landY = y;
      }
    }
    grain.run = 0;
    if (landX < 0) {
      continue;
    }
    uint8_t &from = grid_[index(grain.x, grain.y)];
    grid_[index(landX, landY)] = static_cast<uint8_t>(from & ~kCellMovingBit);
    from = kCellEmpty;
    grain.x = static_cast<uint16_t>(landX);
    grain.y = static_cast<uint8_t>(landY);
    ++displaced;
  }
  return displaced;
}

void SandSim::setDam(int cellX, int cellY) {
  damX_ = cellX < 0 ? 0 : (cellX >= kCols ? kCols - 1 : cellX);
  damY_ = cellY < 0 ? 0 : (cellY >= kRows ? kRows - 1 : cellY);
  damActive_ = true;
}

void SandSim::clearDam() { damActive_ = false; }

bool SandSim::meterNeck(int dir) {
  if (!attached() || !neck_ || (dir != 1 && dir != -1)) {
    return false;
  }
  const int fromX = kNeckCol - dir;
  const int toX = kNeckCol + dir;
  const int fromY = nearestRow(kNeckRow, [&](int y) { return (grid_[index(fromX, y)] & kCellTypeMask) >= kCellGrainFirst; });
  if (fromY < 0) {
    return false;
  }
  const int toY = nearestRow(fromY, [&](int y) { return canEnter(toX, y, false); });
  if (toY < 0) {
    return false;
  }
  for (int i = 0; i < kGrainCount; ++i) {
    Grain &grain = grains_[i];
    if (grain.x != fromX || grain.y != fromY) {
      continue;
    }
    uint8_t &from = grid_[index(fromX, fromY)];
    grid_[index(toX, toY)] = static_cast<uint8_t>((from & kCellTypeMask) | kCellMovingBit);
    from = kCellEmpty;
    grain.x = static_cast<uint16_t>(toX);
    grain.y = static_cast<uint8_t>(toY);
    grain.run = 0;
    grain.flags |= kGrainCarried;
    return true;
  }
  return false;  // unreachable while the grid and the grains agree
}

int SandSim::countBelowX(int x) const {
  if (!attached()) {
    return 0;
  }
  int count = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    count += grains_[i].x < x ? 1 : 0;
  }
  return count;
}

uint8_t SandSim::pegGlow(int x, int y) const {
  if (!glowing_ || x < 0 || x >= kCols || y < 0 || y >= kRows || !pegAt(x, y) || (neck_ && x == kNeckCol)) {
    return 0;
  }
  return pegGlow_[glowSlot(x, y)];
}

bool SandSim::decayGlow(uint8_t step) {
  if (!glowing_) {
    return false;
  }
  bool any = false;
  for (uint8_t &glow : pegGlow_) {
    glow = glow > step ? static_cast<uint8_t>(glow - step) : 0;
    any = any || glow != 0;
  }
  glowing_ = any;
  return any;
}

void SandSim::glowNearest(int cellX, int cellY) {
  int bestX = -1;
  int bestY = -1;
  int bestDistance = 0;
  const int column = cellX / kPegSpacingX;
  for (int c = column - 2; c <= column + 2; ++c) {
    const int x = c * kPegSpacingX;
    for (int y = 1; y < kRows - 1; ++y) {
      if (x < 0 || x >= kCols || !pegAt(x, y) || (neck_ && x == kNeckCol)) {
        continue;
      }
      const int distance = (x - cellX) * (x - cellX) + (y - cellY) * (y - cellY);
      if (bestX < 0 || distance < bestDistance) {
        bestX = x;
        bestY = y;
        bestDistance = distance;
      }
    }
  }
  if (bestX >= 0) {
    pegGlow_[glowSlot(bestX, bestY)] = 255;
    glowing_ = true;
  }
}

float SandSim::meanX() const {
  if (!attached()) {
    return 0.0f;
  }
  uint32_t sum = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    sum += grains_[i].x;
  }
  return static_cast<float>(sum) / static_cast<float>(kGrainCount);
}

uint32_t SandSim::checksum() const {
  if (!attached()) {
    return 0;
  }
  uint32_t hash = 2166136261u;  // FNV-1a
  for (size_t i = 0; i < kGridBytes; ++i) {
    hash = (hash ^ grid_[i]) * 16777619u;
  }
  for (int i = 0; i < kGrainCount; ++i) {
    const Grain &grain = grains_[i];
    hash = (hash ^ grain.x) * 16777619u;
    hash = (hash ^ grain.y) * 16777619u;
    hash = (hash ^ grain.run) * 16777619u;
    hash = (hash ^ grain.flags) * 16777619u;
  }
  return hash;
}

}  // namespace lab::rainstick
