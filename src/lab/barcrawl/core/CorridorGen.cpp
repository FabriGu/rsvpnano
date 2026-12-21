#include "lab/barcrawl/core/CorridorGen.h"

#include <algorithm>

#include "lab/core/Rng.h"

namespace lab::barcrawl {

namespace {

int widthOf(HazardKind kind) {
  switch (kind) {
    case HazardKind::Boulder:
      return kBoulderW;
    case HazardKind::Walker:
      return kWalkerW;
    case HazardKind::Lava:
      return kLavaMinW;
  }
  return kBoulderW;
}

// Leftmost allowed left edge. A walker also has to stay out of aggro range of
// the start.
int minLeftOf(HazardKind kind) {
  if (kind == HazardKind::Walker) {
    return std::max(kHazardMinX, kStartX + kWalkerSafeSpawnPx - kWalkerW / 2);
  }
  return kHazardMinX;
}

// Consecutive small seeds must not give look-alike corridors, and xorshift
// starts slowly from a sparse state, so the seed is hashed first.
uint32_t mixSeed(uint32_t seed, uint8_t corridorIndex) {
  uint32_t z = seed + 0x9E3779B9u * (static_cast<uint32_t>(corridorIndex) + 1u);
  z ^= z >> 16;
  z *= 0x85EBCA6Bu;
  z ^= z >> 13;
  z *= 0xC2B2AE35u;
  z ^= z >> 16;
  return z;
}

// Packs the hazards to the left with the minimum gaps, then pushes them right
// by the extra gap in front of each one. Returns the right edge of the last one.
int layout(Corridor &corridor, const int *extraGap) {
  int cursor = kHazardMinX;
  for (int i = 0; i < corridor.hazardCount; ++i) {
    Hazard &hazard = corridor.hazards[i];
    cursor += extraGap != nullptr ? extraGap[i] : 0;
    const int left = std::max(cursor, minLeftOf(hazard.kind));
    hazard.left = static_cast<int16_t>(left);
    cursor = left + hazard.w + kHazardGapPx;
  }
  return cursor - kHazardGapPx;
}

static_assert(kMaxBouldersPerCorridor + kMaxWalkersPerCorridor + kMaxLavaPerCorridor >=
                  kMaxGeneratedHazards,
              "the kind picker below always finds a kind with room");

}  // namespace

Twist twistForDay(int32_t day) {
  static constexpr Twist kByWeekday[7] = {Twist::LongRun,  Twist::None,     Twist::FastCollapse,
                                          Twist::None,     Twist::FastSaws, Twist::None,
                                          Twist::LongLava};
  return kByWeekday[weekdayOf(day)];
}

const char *twistName(Twist twist) {
  switch (twist) {
    case Twist::None: return "PLAIN";
    case Twist::FastCollapse: return "FAST COLLAPSE";
    case Twist::FastSaws: return "FAST SAWS";
    case Twist::LongLava: return "LONG LAVA";
    case Twist::LongRun: return "7 CORRIDORS";
  }
  return "PLAIN";
}

const char *weekdayName(int32_t day) {
  static constexpr const char *kNames[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  return kNames[weekdayOf(day)];
}

int lavaMaxWidthFor(uint16_t offMs) {
  const float crossPx =
      kBoulderSpeedFactor * kHeroMaxSpeedPxS * static_cast<float>(offMs) / 1000.0f;
  return static_cast<int>(crossPx) - kLavaCrossMarginPx;
}

void applyDifficulty(Corridor &corridor, uint8_t corridorIndex, Twist twist) {
  const int k = corridorIndex;
  corridor.index = corridorIndex;
  corridor.lavaOffMs = static_cast<uint16_t>(
      std::max<int>(kLavaOffMinMs, static_cast<int>(kLavaOffBaseMs) - kLavaOffStepMs * k));
  corridor.lavaWarnMs = kLavaWarnMs;
  corridor.lavaOnMs = static_cast<uint16_t>(kLavaOnBaseMs + kLavaOnStepMs * k);
  const float sawFactor = twist == Twist::FastSaws ? kTwistSawFactor : 1.0f;
  corridor.walkerSpeedPxS =
      std::min(kWalkerMaxSpeedPxS,
               kWalkerBaseSpeedPxS + kWalkerSpeedPerCorridorPxS * static_cast<float>(k)) *
      sawFactor;
  corridor.collapseSpeedPxS =
      kCollapseBaseSpeedPxS + kCollapseSpeedPerCorridorPxS * static_cast<float>(k);
  if (twist == Twist::FastCollapse) {
    corridor.collapseSpeedPxS *= kTwistCollapseFactor;
  } else if (twist == Twist::LongLava) {
    corridor.lavaOnMs = static_cast<uint16_t>(static_cast<float>(corridor.lavaOnMs) * kTwistLavaOnFactor);
  }
}

LavaPhase lavaPhaseAt(const Corridor &corridor, uint16_t phaseMs, uint32_t corridorMs) {
  LavaPhase phase;
  const uint32_t period = corridor.lavaPeriodMs();
  const uint32_t t = (corridorMs + phaseMs) % period;
  const uint32_t warnStart = corridor.lavaOffMs;
  const uint32_t liveStart = warnStart + corridor.lavaWarnMs;
  if (t < warnStart) {
    phase.state = LavaState::Off;
    phase.msUntilLive = liveStart - t;
  } else if (t < liveStart) {
    phase.state = LavaState::Warn;
    phase.msUntilLive = liveStart - t;
  } else {
    phase.state = LavaState::Live;
    phase.msUntilLive = 0;
  }
  return phase;
}

Corridor generate(uint32_t seed, uint8_t corridorIndex, Twist twist) {
  Corridor corridor;
  corridor.seed = seed;
  applyDifficulty(corridor, corridorIndex, twist);

  core::Rng rng(mixSeed(seed, corridorIndex));
  for (int i = 0; i < 4; ++i) {
    rng.next();
  }

  const int count = std::min<int>(kBaseHazards + corridorIndex, kMaxGeneratedHazards);

  // 1. Which hazards. Every corridor has the signature boulder and a walker;
  //    lava joins from the second corridor.
  HazardKind kinds[kMaxGeneratedHazards];
  if (count <= 2) {
    kinds[0] = HazardKind::Boulder;
    kinds[1] = HazardKind::Walker;
  } else {
    int boulders = 1;
    int walkers = 1;
    int lavas = 1;
    kinds[0] = HazardKind::Boulder;
    kinds[1] = HazardKind::Walker;
    kinds[2] = HazardKind::Lava;
    for (int i = 3; i < count; ++i) {
      // The caps add up to at least kMaxGeneratedHazards (static_assert above),
      // so one of the three always has room.
      for (uint32_t pick = rng.below(3);; pick = (pick + 1) % 3) {
        if (pick == 0 && boulders < kMaxBouldersPerCorridor) {
          kinds[i] = HazardKind::Boulder;
          ++boulders;
          break;
        }
        if (pick == 1 && walkers < kMaxWalkersPerCorridor) {
          kinds[i] = HazardKind::Walker;
          ++walkers;
          break;
        }
        if (pick == 2 && lavas < kMaxLavaPerCorridor) {
          kinds[i] = HazardKind::Lava;
          ++lavas;
          break;
        }
      }
    }
    // Shuffle, then make sure a walker is not first: it would have to sit so
    // far right that the rest could not fit.
    for (int i = count - 1; i > 0; --i) {
      std::swap(kinds[i], kinds[rng.below(static_cast<uint32_t>(i) + 1)]);
    }
    for (int i = 0; i < count && kinds[0] == HazardKind::Walker; ++i) {
      if (kinds[i] != HazardKind::Walker) {
        std::swap(kinds[0], kinds[i]);
      }
    }
  }

  corridor.hazardCount = static_cast<uint8_t>(count);
  const uint32_t period = corridor.lavaPeriodMs();
  for (int i = 0; i < count; ++i) {
    Hazard &hazard = corridor.hazards[i];
    hazard.kind = kinds[i];
    hazard.w = static_cast<int16_t>(widthOf(kinds[i]));
    hazard.phaseMs =
        kinds[i] == HazardKind::Lava ? static_cast<uint16_t>(rng.below(period)) : 0;
  }

  // 2. How much room is left once everything is packed left at minimum size.
  // The host tests prove it is never negative for the caps above.
  int slack = kHazardMaxX - layout(corridor, nullptr);

  // 3. Widen the lavas, never past what one off phase lets the hero cross.
  const int lavaCap = std::min(kLavaMaxW, lavaMaxWidthFor(corridor.lavaOffMs));
  for (int i = 0; i < corridor.hazardCount; ++i) {
    Hazard &hazard = corridor.hazards[i];
    if (hazard.kind != HazardKind::Lava || lavaCap <= kLavaMinW) {
      continue;
    }
    const int steps = (lavaCap - kLavaMinW) / 2;
    int grow = static_cast<int>(rng.below(static_cast<uint32_t>(steps) + 1)) * 2;
    grow = std::min(grow, slack - (slack & 1));
    hazard.w = static_cast<int16_t>(hazard.w + grow);
    slack -= grow;
  }

  // 4. Share the rest out as extra gaps. One share is the space after the
  //    last hazard and is simply not used.
  int weights[kMaxGeneratedHazards + 1];
  int weightSum = 0;
  for (int i = 0; i <= corridor.hazardCount; ++i) {
    weights[i] = static_cast<int>(rng.below(100)) + 1;
    weightSum += weights[i];
  }
  int extraGap[kMaxGeneratedHazards];
  for (int i = 0; i < corridor.hazardCount; ++i) {
    extraGap[i] = slack * weights[i] / weightSum;
  }
  layout(corridor, extraGap);
  return corridor;
}

uint8_t validate(const Corridor &corridor) {
  uint8_t violations = 0;
  const int expected = std::min<int>(kBaseHazards + corridor.index, kMaxGeneratedHazards);
  if (corridor.hazardCount != expected || corridor.hazardCount > kMaxEntities) {
    violations |= kRuleCount;
  }
  const int lavaCap = std::min(kLavaMaxW, lavaMaxWidthFor(corridor.lavaOffMs));
  int previousRight = -1;
  const int count = std::min<int>(corridor.hazardCount, kMaxEntities);
  for (int i = 0; i < count; ++i) {
    const Hazard &hazard = corridor.hazards[i];
    const int left = hazard.left;
    const int right = hazard.left + hazard.w;
    if (left < kStartX + kStartClearPx) {
      violations |= kRuleStartClear;
    }
    if (right > kExitX - kExitClearPx) {
      violations |= kRuleExitClear;
    }
    if (left < kHazardMinX || right > kHazardMaxX || hazard.w <= 0) {
      violations |= kRuleZone;
    }
    if (previousRight >= 0 && left - previousRight < kHazardGapPx) {
      violations |= kRuleGap;
    }
    previousRight = right;
    if (hazard.kind == HazardKind::Lava && (hazard.w < kLavaMinW || hazard.w > lavaCap)) {
      violations |= kRuleLavaWidth;
    }
    if (hazard.kind == HazardKind::Walker) {
      const int centre = left + hazard.w / 2;
      if (centre - kWalkerIdleWigglePx - kStartX <= kAggroPx) {
        violations |= kRuleWalkerAggro;
      }
    }
  }
  return violations;
}

}  // namespace lab::barcrawl
