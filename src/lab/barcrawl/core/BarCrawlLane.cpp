#include "lab/barcrawl/core/BarCrawlLane.h"

#include <algorithm>
#include <cmath>

namespace lab::barcrawl {

namespace {

constexpr int kWipeEdgePx = 4;
constexpr int kKillMarkHalfPx = 7;
constexpr int kCollapseEdgePx = 2;
constexpr uint16_t kEmberShimmerMs = 200;
constexpr uint16_t kBubbleStepMs = 50;
constexpr int kBubblePeriodPx = 8;
// Death burst: particle i leaves at (kParticleSpreadPxS * (i - middle),
// -(kParticleLiftPxS + a little per particle)) and falls under kParticleGravity.
constexpr float kParticleSpreadPxS = 34.0f;
constexpr float kParticleLiftPxS = 70.0f;
constexpr float kParticleLiftStepPxS = 26.0f;
constexpr float kParticleGravityPxS2 = 420.0f;

int roundToInt(float value) { return static_cast<int>(std::floor(value + 0.5f)); }

void fillRows(uint16_t *out, int rows, int from, int to, uint16_t color) {
  from = std::max(0, from);
  to = std::min(rows, to);
  for (int row = from; row < to; ++row) {
    out[row] = color;
  }
}

}  // namespace

void Lane::prepare(const Game &game, const LanePalette &palette, uint32_t animMs,
                   bool ghostVisible, float ghostX) {
  palette_ = palette;
  flicker_ = ((animMs / kLavaFlickerMs) & 1u) != 0;
  gatePhase_ = ((animMs / kGateBlinkMs) & 1u) != 0 ? kGateDashPx : 0;
  emberShift_ = static_cast<int>((animMs / kEmberShimmerMs) & 1u);
  bubbleShift_ = static_cast<int>((animMs / kBubbleStepMs) % kBubblePeriodPx);

  itemCount_ = 0;
  for (int i = 0; i < game.entityCount() && itemCount_ < kMaxEntities; ++i) {
    const Entity &entity = game.entity(i);
    if (!entity.alive) {
      continue;
    }
    Item &item = items_[itemCount_++];
    item.kind = entity.kind;
    item.left = static_cast<int16_t>(roundToInt(entity.x));
    item.right = static_cast<int16_t>(item.left + entity.w);
    item.state = 0;
    if (entity.kind == EntityKind::Lava) {
      item.state = static_cast<uint8_t>(game.lavaPhase(entity).state);
    } else if (entity.kind == EntityKind::Walker) {
      item.state = entity.charging ? 1 : 0;
    }
  }

  const Phase phase = game.phase();
  heroVisible_ = phase == Phase::Playing || phase == Phase::Clearing;
  heroLeft_ = roundToInt(game.hero().x);
  heroFacing_ = game.heroFacing();
  ghostVisible_ = ghostVisible && phase == Phase::Playing;
  ghostLeft_ = roundToInt(ghostX);
  wallX_ = phase == Phase::Playing || phase == Phase::Dying ? static_cast<int>(game.collapseX()) : 0;
  const uint32_t corridorMs = game.corridorMs();
  const uint32_t tellStart = kCollapseStartMs - kCollapseTellMs;
  collapseTell_ = phase == Phase::Playing && corridorMs >= tellStart &&
                  corridorMs < kCollapseStartMs &&
                  (((corridorMs - tellStart) / kCollapseTellBlinkMs) & 1u) == 0;

  pokeVisible_ = phase == Phase::Playing && game.pokeActive();
  pokeCenter_ = roundToInt(game.hero().center());
  killMarkVisible_ = game.killMarkMs() > 0;
  killMarkX_ = roundToInt(game.killMarkX());

  particleCount_ = 0;
  if (phase == Phase::Dying) {
    const float t = static_cast<float>(game.phaseMs()) / 1000.0f;
    particleCount_ = kParticleCount;
    for (int i = 0; i < kParticleCount; ++i) {
      const float vx = kParticleSpreadPxS * (static_cast<float>(i) - (kParticleCount - 1) * 0.5f);
      const float vy = -(kParticleLiftPxS + kParticleLiftStepPxS * static_cast<float>((i * 37) % 7));
      particleX_[i] = static_cast<int16_t>(roundToInt(game.deathX() + vx * t));
      particleDy_[i] =
          static_cast<int16_t>(roundToInt(vy * t + 0.5f * kParticleGravityPxS2 * t * t));
    }
  }

  wipeX_ = -1;
  if (phase == Phase::Clearing) {
    const uint32_t done = std::min<uint32_t>(game.phaseMs(), kClearWipeMs);
    wipeX_ = kWorldW - static_cast<int>(static_cast<uint32_t>(kWorldW) * done / kClearWipeMs);
  } else if (phase == Phase::Done) {
    wipeX_ = 0;
  }
}

void Lane::column(int x, int rows, uint16_t *out) const {
  if (rows <= 0 || out == nullptr) {
    return;
  }
  const uint16_t background = palette_.background;
  std::fill(out, out + rows, background);

  if (wipeX_ >= 0 && x >= wipeX_) {
    // Corridor clear: a curtain wiped in from the exit.
    std::fill(out, out + rows, x < wipeX_ + kWipeEdgePx ? palette_.bright : palette_.background);
    return;
  }

  fillRows(out, rows, rows - kFloorPx, rows, palette_.ember);

  if (x >= kExitX && x < kExitX + kGateW) {
    for (int row = 0; row < rows; ++row) {
      if (((row + gatePhase_) / kGateDashPx) % 2 == 0) {
        out[row] = palette_.gate;
      }
    }
  }

  for (int i = 0; i < itemCount_; ++i) {
    const Item &item = items_[i];
    if (x < item.left || x >= item.right) {
      continue;
    }
    const int col = x - item.left;
    const int width = item.right - item.left;
    switch (item.kind) {
      case EntityKind::Lava: {
        const LavaState state = static_cast<LavaState>(item.state);
        if (state == LavaState::Off) {
          const int height = rows * kLavaOffHeightPct / 100;
          for (int row = rows - height; row < rows; ++row) {
            if (((x + row + emberShift_) & 1) == 0) {
              out[row] = palette_.ember;
            }
          }
        } else if (state == LavaState::Warn) {
          const int height = rows * kLavaWarnHeightPct / 100 - (flicker_ ? kLavaFlickerPx : 0);
          fillRows(out, rows, rows - height, rows, palette_.lava);
        } else {
          const int height = rows * kLavaLiveHeightPct / 100;
          for (int row = rows - height; row < rows; ++row) {
            out[row] = ((row + bubbleShift_) % kBubblePeriodPx) == 0 ? background : palette_.lava;
          }
        }
        break;
      }
      case EntityKind::Walker: {
        const int height = rows * kWalkerHeightPct / 100 -
                           (col % kWalkerToothCols) * kWalkerToothStepPx +
                           (item.state != 0 ? kWalkerChargePx : 0);
        fillRows(out, rows, rows - height, rows, palette_.walker);
        break;
      }
      case EntityKind::Boulder: {
        const int height = rows * kBoulderHeightPct / 100;
        const int top = rows - kFloorPx - height;
        const int fromEdge = std::min(col, width - 1 - col);
        const int inset = fromEdge == 0 ? 4 : (fromEdge == 1 ? 2 : (fromEdge == 2 ? 1 : 0));
        fillRows(out, rows, top + inset, top + height - inset, palette_.boulder);
        break;
      }
      case EntityKind::None:
      case EntityKind::Hero:
        break;
    }
  }

  if (wallX_ > 0 && x < wallX_) {
    // The collapsed floor swallows whatever was there.
    for (int row = 0; row < rows; ++row) {
      out[row] = ((x + row) & 3) < 2 ? palette_.collapse : palette_.background;
    }
    if (x >= wallX_ - kCollapseEdgePx) {
      std::fill(out, out + rows, palette_.bright);
    }
  }

  if (collapseTell_ && x < kCollapseTellCols) {
    std::fill(out, out + rows, palette_.bright);
  }

  const int middle = rows / 2;

  if (killMarkVisible_ && x >= killMarkX_ - kKillMarkHalfPx && x <= killMarkX_ + kKillMarkHalfPx) {
    const bool side = x == killMarkX_ - kKillMarkHalfPx || x == killMarkX_ + kKillMarkHalfPx;
    if (side) {
      fillRows(out, rows, middle - kKillMarkHalfPx, middle + kKillMarkHalfPx + 1, palette_.bright);
    } else {
      fillRows(out, rows, middle - kKillMarkHalfPx, middle - kKillMarkHalfPx + 1, palette_.bright);
      fillRows(out, rows, middle + kKillMarkHalfPx, middle + kKillMarkHalfPx + 1, palette_.bright);
    }
  }

  if (ghostVisible_ && x >= ghostLeft_ && x < ghostLeft_ + kHeroW) {
    const int col = x - ghostLeft_;
    if (col < kGhostOutlinePx || col >= kHeroW - kGhostOutlinePx) {
      std::fill(out, out + rows, palette_.ghost);
    } else {
      fillRows(out, rows, 0, kGhostOutlinePx, palette_.ghost);
      fillRows(out, rows, rows - kGhostOutlinePx, rows, palette_.ghost);
    }
  }

  if (heroVisible_ && x >= heroLeft_ && x < heroLeft_ + kHeroW) {
    std::fill(out, out + rows, palette_.hero);
    const int col = x - heroLeft_;
    if (heroFacing_ >= 0 ? col >= kHeroNotchFromCol : col < kHeroW - kHeroNotchFromCol) {
      fillRows(out, rows, kHeroNotchRow, kHeroNotchRow + kHeroNotchH, background);
    }
  }

  if (pokeVisible_) {
    const int top = middle - kPokeBracketH / 2;
    const int bottom = middle + kPokeBracketH / 2;
    const int leftSpine = pokeCenter_ - kPokeReachPx;
    const int rightSpine = pokeCenter_ + kPokeReachPx - 2;
    const bool onSpine = (x >= leftSpine && x < leftSpine + 2) || (x >= rightSpine && x < rightSpine + 2);
    const bool onArm = (x >= leftSpine && x < leftSpine + kPokeBracketArmPx) ||
                       (x > rightSpine + 2 - kPokeBracketArmPx && x < rightSpine + 2);
    if (onSpine) {
      fillRows(out, rows, top, bottom, palette_.bright);
    } else if (onArm) {
      fillRows(out, rows, top, top + 2, palette_.bright);
      fillRows(out, rows, bottom - 2, bottom, palette_.bright);
    }
  }

  for (int i = 0; i < particleCount_; ++i) {
    if (x >= particleX_[i] - 1 && x <= particleX_[i] + 1) {
      const int row = middle + particleDy_[i];
      fillRows(out, rows, row - 1, row + 2, palette_.bright);
    }
  }
}

}  // namespace lab::barcrawl
