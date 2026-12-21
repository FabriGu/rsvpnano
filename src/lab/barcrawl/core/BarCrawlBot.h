#pragma once

#include <cmath>

#include "lab/barcrawl/core/BarCrawlGame.h"

namespace lab::barcrawl {

// A scripted player: full tilt toward the exit, stop in front of lava that is
// not safely off, poke walkers in reach, push boulders. It is the solvability
// check (the host tests run it over every generated corridor and twist) AND
// the daily par (parMs below, shown on the title and scored against). It
// reads the game state directly, which a person cannot, so par is a target to
// race, not a difficulty estimate.
class Bot {
 public:
  static constexpr float kTiltG = 0.6f;         // past full speed at every sensitivity
  static constexpr float kPokeMarginPx = 4.0f;  // poke this far inside the reach
  static constexpr float kStopGapPx = 4.0f;     // decide this close to a lava's edge
  static constexpr float kLavaMarginPx = 4.0f;
  static constexpr float kLavaMarginMs = 80.0f;
  static constexpr float kPushLookAheadPx = 60.0f;  // a boulder this close will be caught mid-lava

  Inputs decide(const Game &game) const {
    Inputs inputs;
    if (game.phase() != Phase::Playing) {
      return inputs;
    }
    const Entity &hero = game.hero();
    float tilt = kTiltG;

    // Walkers: poke the ones in reach; back off from one that is too close
    // while the poke is still cooling down.
    bool threatened = false;
    for (int i = 0; i < game.entityCount(); ++i) {
      const Entity &walker = game.entity(i);
      if (!walker.alive || walker.kind != EntityKind::Walker) {
        continue;
      }
      const float distance = std::fabs(walker.center() - hero.center());
      if (distance <= static_cast<float>(kPokeReachPx) - kPokeMarginPx) {
        if (game.pokeReady()) {
          inputs.poke = true;
        } else if (!game.pokeActive()) {
          threatened = true;
        }
      }
    }

    // Lava: only step in when there is time to get out the far side.
    bool boulderClose = false;
    for (int i = 0; i < game.entityCount(); ++i) {
      const Entity &boulder = game.entity(i);
      if (boulder.alive && boulder.kind == EntityKind::Boulder && boulder.x >= hero.x &&
          boulder.x - hero.right() < kPushLookAheadPx) {
        boulderClose = true;
      }
    }
    const float speed = kHeroMaxSpeedPxS * (boulderClose ? kBoulderSpeedFactor : 1.0f);
    for (int i = 0; i < game.entityCount(); ++i) {
      const Entity &lava = game.entity(i);
      if (!lava.alive || lava.kind != EntityKind::Lava || lava.right() <= hero.x) {
        continue;
      }
      if (hero.right() > lava.x) {
        continue;  // already in it: keep going
      }
      if (lava.x - hero.right() > kStopGapPx) {
        continue;  // not there yet
      }
      const float crossPx = lava.right() - hero.x + kLavaMarginPx;
      const float needMs = crossPx / speed * 1000.0f + kLavaMarginMs;
      if (static_cast<float>(game.lavaPhase(lava).msUntilLive) < needMs) {
        tilt = 0.0f;
      }
    }

    if (threatened) {
      tilt = -kTiltG;
    }
    inputs.tiltG = tilt;
    return inputs;
  }
};

// The bot's time for a whole run on these corridors (Sensitivity::Med), death
// penalties included. 0 when it has not finished after kParCapMs of play.
// Deterministic: the same (baseSeed, twist) always gives the same par.
inline uint32_t parMs(uint32_t baseSeed, Twist twist) {
  Game game;
  game.startRun(baseSeed, Sensitivity::Med, twist);
  const Bot bot;
  for (uint32_t simMs = 0; game.phase() != Phase::Done; simMs += kSimStepMs) {
    if (simMs > kParCapMs) {
      return 0;
    }
    game.advance(kSimStepMs, bot.decide(game));
  }
  return game.totalMs();
}

// parMs for one (seed, twist), run on first use and kept: the mode holds one
// for the day and one for a practice seed.
struct ParCache {
  bool valid = false;
  uint32_t seed = 0;
  Twist twist = Twist::None;
  uint32_t ms = 0;

  // computed is set when this call ran the bot (the mode logs how long it took).
  uint32_t get(uint32_t forSeed, Twist forTwist, bool *computed = nullptr) {
    const bool fresh = !valid || seed != forSeed || twist != forTwist;
    if (fresh) {
      *this = ParCache{true, forSeed, forTwist, parMs(forSeed, forTwist)};
    }
    if (computed != nullptr) {
      *computed = fresh;
    }
    return ms;
  }
};

}  // namespace lab::barcrawl
