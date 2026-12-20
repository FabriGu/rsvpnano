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

constexpr int8_t kWalkDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int8_t kWalkDy[8] = {0, 1, 1, 1, 0, -1, -1, -1};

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
  flashCount_ = 0;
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

void SandSim::reset(uint32_t seed) {
  rng_.reseed(seed);
  gravity_.reset();
  stepIndex_ = 0;
  impactCount_ = 0;
  impactOverflow_ = 0;
  moved_ = 0;
  mobile_ = 0;
  flashCount_ = 0;
  damActive_ = false;
  if (!attached()) {
    return;
  }

  std::memset(grid_, kCellEmpty, kGridBytes);
  for (int x = 0; x < kCols; ++x) {
    grid_[index(x, 0)] = kCellSolid;
    grid_[index(x, kRows - 1)] = kCellSolid;
    for (int y = 1; y < kRows - 1; ++y) {
      if (pegAt(x, y)) {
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

void SandSim::emitImpact(Grain &grain, uint8_t &cell, ImpactKind kind) {
  if ((grain.flags & kGrainFlash) == 0) {
    grain.flags |= kGrainFlash;
    cell |= kCellFlashBit;
    ++flashCount_;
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
    if (!mobile) {
      grain.run = 0;
      *cell = static_cast<uint8_t>(*cell & ~kCellMovingBit);
      continue;
    }
    ++mobile_;

    const uint32_t random = rng_.next();
    if ((random >> 8) >= moveBelow) {
      continue;  // slower this step; still rolling
    }

    const int nextX = static_cast<int>(grain.x) + dir;
    const int y = grain.y;
    int targetY = -1;
    bool stoppedHard = false;  // by the tube end or by resting sand
    if (nextX < 0 || nextX >= kCols) {
      stoppedHard = true;
    } else if (isFree(nextX, y)) {
      targetY = y;
    } else {
      const uint8_t ahead = grid_[index(nextX, y)];
      const uint8_t type = ahead & kCellTypeMask;
      if (type == kCellSolid) {
        // y is never a wall row, so a solid cell straight ahead is a peg.
        if (grain.run >= kMinRunCells) {
          emitImpact(grain, *cell, ImpactKind::Peg);
        }
      } else if (type >= kCellGrainFirst) {
        stoppedHard = (ahead & kCellMovingBit) == 0;
      }
      const int first = (random & 1u) != 0 ? -1 : 1;
      if (isFree(nextX, y + first)) {
        targetY = y + first;
      } else if (isFree(nextX, y - first)) {
        targetY = y - first;
      }
    }

    if (targetY < 0) {
      if (stoppedHard && grain.run >= kPileRunCells) {
        emitImpact(grain, *cell, ImpactKind::Pile);
      }
      grain.run = 0;
      *cell = static_cast<uint8_t>(*cell & ~kCellMovingBit);
      continue;
    }

    uint8_t *target = &grid_[index(nextX, targetY)];
    *target = static_cast<uint8_t>((*cell & (kCellTypeMask | kCellFlashBit)) | kCellMovingBit);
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
    const int startX = grain.x;
    const int startY = grain.y;
    int x = startX;
    int y = startY;
    for (int hop = 0; hop < kScatterCells; ++hop) {
      const uint32_t direction = rng_.next() >> 29;  // 0..7
      const int nextX = x + kWalkDx[direction];
      const int nextY = y + kWalkDy[direction];
      // Rows 0 and kRows - 1 are solid, so nextY can never leave the grid.
      if (!isFree(nextX, nextY)) {
        continue;
      }
      uint8_t &from = grid_[index(x, y)];
      grid_[index(nextX, nextY)] = static_cast<uint8_t>(from & ~kCellMovingBit);
      from = kCellEmpty;
      x = nextX;
      y = nextY;
    }
    grain.x = static_cast<uint16_t>(x);
    grain.y = static_cast<uint8_t>(y);
    grain.run = 0;
    if (x != startX || y != startY) {
      ++displaced;
    }
  }
  return displaced;
}

void SandSim::setDam(int cellX, int cellY) {
  damX_ = cellX < 0 ? 0 : (cellX >= kCols ? kCols - 1 : cellX);
  damY_ = cellY < 0 ? 0 : (cellY >= kRows ? kRows - 1 : cellY);
  damActive_ = true;
}

void SandSim::clearDam() { damActive_ = false; }

bool SandSim::clearFlashes() {
  if (!attached() || flashCount_ == 0) {
    return false;
  }
  for (int i = 0; i < kGrainCount; ++i) {
    Grain &grain = grains_[i];
    if ((grain.flags & kGrainFlash) == 0) {
      continue;
    }
    grain.flags = static_cast<uint8_t>(grain.flags & ~kGrainFlash);
    uint8_t &cell = grid_[index(grain.x, grain.y)];
    cell = static_cast<uint8_t>(cell & ~kCellFlashBit);
  }
  flashCount_ = 0;
  return true;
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
