#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "lab/barcrawl/core/BarCrawlBot.h"
#include "lab/barcrawl/core/BarCrawlDaily.h"
#include "lab/barcrawl/core/BarCrawlGame.h"
#include "lab/barcrawl/core/BarCrawlGhost.h"
#include "lab/barcrawl/core/BarCrawlInput.h"
#include "lab/barcrawl/core/BarCrawlLane.h"
#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/barcrawl/core/CorridorGen.h"
#include "lab/core/MotionMath.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"

// Host self-check for the Bar Crawl Lab mode (see the pick spec, "HOST
// SELF-CHECK"). Everything here runs the same code the device runs.

using namespace lab::barcrawl;

namespace {

constexpr float kFullTilt = 0.6f;  // beyond kTiltFullG at every sensitivity
constexpr uint32_t kSeeds = 400;
constexpr uint8_t kCorridors = 5;
constexpr float kStepS = kSimStepMs / 1000.0f;
char gMessage[160];

Corridor emptyCorridor(uint8_t index = 0) {
  Corridor corridor;
  applyDifficulty(corridor, index);
  corridor.hazardCount = 0;
  return corridor;
}

// A corridor nothing chases the hero in, for tests about one rule at a time.
Corridor calmCorridor() {
  Corridor corridor = emptyCorridor();
  corridor.collapseSpeedPxS = 0.0f;
  return corridor;
}

void add(Corridor &corridor, HazardKind kind, int left, int width, uint16_t phaseMs = 0) {
  corridor.hazards[corridor.hazardCount++] =
      Hazard{kind, static_cast<int16_t>(left), static_cast<int16_t>(width), phaseMs};
}

Inputs tilt(float g) {
  Inputs inputs;
  inputs.tiltG = g;
  return inputs;
}

// Runs the game for ms with the same inputs; poke and quake are sent once.
Events run(Game &game, uint32_t ms, Inputs inputs) {
  Events all;
  for (uint32_t t = 0; t < ms; t += kSimStepMs) {
    all.bits |= game.advance(kSimStepMs, inputs).bits;
    inputs.poke = false;
    inputs.quake = false;
  }
  return all;
}

const Entity *findKind(const Game &game, EntityKind kind, int nth = 0) {
  for (int i = 0; i < game.entityCount(); ++i) {
    if (game.entity(i).kind == kind && nth-- == 0) {
      return &game.entity(i);
    }
  }
  return nullptr;
}

Entity *findKindForTest(Game &game, EntityKind kind, int nth = 0) {
  for (int i = 0; i < game.entityCount(); ++i) {
    if (game.entity(i).kind == kind && nth-- == 0) {
      return &game.entityForTest(i);
    }
  }
  return nullptr;
}

bool sameCorridor(const Corridor &a, const Corridor &b) {
  if (a.seed != b.seed || a.index != b.index || a.hazardCount != b.hazardCount ||
      a.lavaOffMs != b.lavaOffMs || a.lavaWarnMs != b.lavaWarnMs || a.lavaOnMs != b.lavaOnMs ||
      a.walkerSpeedPxS != b.walkerSpeedPxS || a.collapseSpeedPxS != b.collapseSpeedPxS) {
    return false;
  }
  for (int i = 0; i < a.hazardCount; ++i) {
    const Hazard &x = a.hazards[i];
    const Hazard &y = b.hazards[i];
    if (x.kind != y.kind || x.left != y.left || x.w != y.w || x.phaseMs != y.phaseMs) {
      return false;
    }
  }
  return true;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------------------
// Generator
// ---------------------------------------------------------------------------

void test_generator_rules_hold_for_2000_corridors() {
  int kindsSeen[3] = {0, 0, 0};
  for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
    for (uint8_t k = 0; k < kCorridors; ++k) {
      const Corridor corridor = generate(seed, k);
      std::snprintf(gMessage, sizeof(gMessage), "seed %u corridor %u", static_cast<unsigned>(seed),
                    static_cast<unsigned>(k));

      TEST_ASSERT_EQUAL_INT_MESSAGE(2 + k, corridor.hazardCount, gMessage);
      TEST_ASSERT_TRUE_MESSAGE(corridor.hazardCount <= kMaxEntities, gMessage);
      TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, validate(corridor), gMessage);

      // The same rules again, written out independently of validate().
      const float lavaLimit = 0.6f * 300.0f * corridor.lavaOffMs / 1000.0f - 12.0f;
      int previousRight = -1000;
      for (int i = 0; i < corridor.hazardCount; ++i) {
        const Hazard &hazard = corridor.hazards[i];
        const int left = hazard.left;
        const int right = hazard.left + hazard.w;
        ++kindsSeen[static_cast<int>(hazard.kind)];
        TEST_ASSERT_TRUE_MESSAGE(left >= 140 && right <= 540, gMessage);    // hazard zone
        TEST_ASSERT_TRUE_MESSAGE(left >= kStartX + 80, gMessage);           // start clear
        TEST_ASSERT_TRUE_MESSAGE(right <= kExitX - 40, gMessage);           // exit clear
        TEST_ASSERT_TRUE_MESSAGE(left - previousRight >= 44, gMessage);     // gap, and in order
        previousRight = right;
        switch (hazard.kind) {
          case HazardKind::Boulder:
            TEST_ASSERT_EQUAL_INT_MESSAGE(kBoulderW, hazard.w, gMessage);
            break;
          case HazardKind::Walker:
            TEST_ASSERT_EQUAL_INT_MESSAGE(kWalkerW, hazard.w, gMessage);
            // Outside aggro range of the start even at the near end of its wiggle.
            TEST_ASSERT_TRUE_MESSAGE(left + hazard.w / 2 - kWalkerIdleWigglePx - kStartX > kAggroPx,
                                     gMessage);
            break;
          case HazardKind::Lava:
            TEST_ASSERT_TRUE_MESSAGE(hazard.w >= kLavaMinW && hazard.w <= kLavaMaxW, gMessage);
            TEST_ASSERT_TRUE_MESSAGE(static_cast<float>(hazard.w) <= lavaLimit, gMessage);
            TEST_ASSERT_TRUE_MESSAGE(hazard.phaseMs < corridor.lavaPeriodMs(), gMessage);
            break;
        }
      }

      if (k == 0) {
        // Corridor 0 teaches push-and-crush: one boulder, then one walker.
        TEST_ASSERT_TRUE_MESSAGE(corridor.hazards[0].kind == HazardKind::Boulder, gMessage);
        TEST_ASSERT_TRUE_MESSAGE(corridor.hazards[1].kind == HazardKind::Walker, gMessage);
      }
    }
  }
  // The generator really uses all three kinds.
  TEST_ASSERT_TRUE(kindsSeen[0] > 400 && kindsSeen[1] > 400 && kindsSeen[2] > 400);
}

void test_generator_same_seed_same_corridor() {
  int different = 0;
  for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
    for (uint8_t k = 0; k < kCorridors; ++k) {
      TEST_ASSERT_TRUE(sameCorridor(generate(seed, k), generate(seed, k)));
      if (!sameCorridor(generate(seed, k), generate(seed + 1, k))) {
        ++different;
      }
    }
  }
  // Neighbouring seeds (neighbouring days) give different corridors.
  TEST_ASSERT_TRUE(different > 1900);
}

void test_generator_rules_hold_for_real_seeds() {
  // The seeds the device actually uses: three years of daily seeds and a
  // spread of practice seeds (top bit set).
  for (int32_t day = 20800; day < 20800 + 1100; ++day) {
    for (uint8_t k = 0; k < kCorridors; ++k) {
      const Corridor corridor = generate(dailySeed(day) + k, k);
      TEST_ASSERT_EQUAL_UINT8(0, validate(corridor));
      TEST_ASSERT_EQUAL_INT(2 + k, corridor.hazardCount);
    }
  }
  for (uint32_t entropy = 1; entropy < 4000000u; entropy += 1777u) {
    for (uint8_t k = 0; k < kCorridors; ++k) {
      const Corridor corridor = generate(practiceSeed(entropy) + k, k);
      TEST_ASSERT_EQUAL_UINT8(0, validate(corridor));
      TEST_ASSERT_EQUAL_INT(2 + k, corridor.hazardCount);
    }
  }
  // validate() does catch a bad corridor.
  Corridor bad = generate(1, 2);
  bad.hazards[1].left = static_cast<int16_t>(bad.hazards[0].left + bad.hazards[0].w + 10);
  TEST_ASSERT_TRUE((validate(bad) & kRuleGap) != 0);
  bad = generate(1, 0);
  bad.hazards[1].left = static_cast<int16_t>(kStartX + 100);  // a walker inside aggro range
  TEST_ASSERT_TRUE((validate(bad) & kRuleWalkerAggro) != 0);
  bad = generate(1, 0);
  bad.hazards[1].left = 560;
  TEST_ASSERT_TRUE((validate(bad) & kRuleExitClear) != 0);
  // An index past the last corridor still gives a fair corridor that fits.
  const Corridor deep = generate(7, 9);
  TEST_ASSERT_EQUAL_INT(kMaxGeneratedHazards, deep.hazardCount);
  TEST_ASSERT_EQUAL_UINT8(0, validate(deep));
}

void test_difficulty_table() {
  for (uint8_t k = 0; k < 12; ++k) {
    const Corridor corridor = emptyCorridor(k);
    const int off = 1500 - 60 * k;
    TEST_ASSERT_EQUAL_INT(off < 1100 ? 1100 : off, corridor.lavaOffMs);
    TEST_ASSERT_EQUAL_INT(400, corridor.lavaWarnMs);
    TEST_ASSERT_EQUAL_INT(900 + 40 * k, corridor.lavaOnMs);
    const float walker = 40.0f + 8.0f * k;
    TEST_ASSERT_FLOAT_WITHIN(0.001f, walker > 90.0f ? 90.0f : walker, corridor.walkerSpeedPxS);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 24.0f + 3.0f * k, corridor.collapseSpeedPxS);
  }
}

void test_lava_cycle_is_off_warn_live() {
  const Corridor corridor = emptyCorridor(0);  // 1500 / 400 / 900
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 0).state == LavaState::Off);
  TEST_ASSERT_EQUAL_UINT32(1900, lavaPhaseAt(corridor, 0, 0).msUntilLive);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 1499).state == LavaState::Off);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 1500).state == LavaState::Warn);
  TEST_ASSERT_EQUAL_UINT32(400, lavaPhaseAt(corridor, 0, 1500).msUntilLive);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 1899).state == LavaState::Warn);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 1900).state == LavaState::Live);
  TEST_ASSERT_EQUAL_UINT32(0, lavaPhaseAt(corridor, 0, 1900).msUntilLive);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 2799).state == LavaState::Live);
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 0, 2800).state == LavaState::Off);
  // The start phase shifts the cycle.
  TEST_ASSERT_TRUE(lavaPhaseAt(corridor, 1900, 0).state == LavaState::Live);
}

// ---------------------------------------------------------------------------
// Solvability
// ---------------------------------------------------------------------------

void test_bot_finishes_every_generated_corridor() {
  const Bot bot;
  int total = 0;
  int deathless = 0;
  int worstDeaths = 0;
  uint32_t worstMs = 0;
  for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
    for (uint8_t k = 0; k < kCorridors; ++k) {
      Game game;
      game.startSingle(generate(seed, k), Sensitivity::Med);
      uint32_t simMs = 0;
      while (game.phase() != Phase::Done && simMs < 45000) {
        game.advance(kSimStepMs, bot.decide(game));
        simMs += kSimStepMs;
      }
      std::snprintf(gMessage, sizeof(gMessage), "seed %u corridor %u: %u ms, %u deaths",
                    static_cast<unsigned>(seed), static_cast<unsigned>(k),
                    static_cast<unsigned>(simMs), static_cast<unsigned>(game.deaths()));
      TEST_ASSERT_TRUE_MESSAGE(game.phase() == Phase::Done, gMessage);
      TEST_ASSERT_TRUE_MESSAGE(game.deaths() <= 3, gMessage);
      ++total;
      deathless += game.deaths() == 0 ? 1 : 0;
      worstDeaths = game.deaths() > worstDeaths ? game.deaths() : worstDeaths;
      worstMs = simMs > worstMs ? simMs : worstMs;
    }
  }
  std::printf("[barcrawl] bot: %d corridors, %d deathless (%.1f%%), worst %d deaths, slowest %.1f s\n",
              total, deathless, 100.0 * deathless / total, worstDeaths, worstMs / 1000.0);
  TEST_ASSERT_EQUAL_INT(2000, total);
  TEST_ASSERT_TRUE_MESSAGE(deathless * 100 >= total * 95, "fewer than 95% of corridors deathless");
}

void test_corridor_zero_teaches_push_and_crush() {
  // The first corridor needs nothing but tilt: lean on the boulder and it
  // crushes the walker and disappears at the gate.
  for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
    Game game;
    game.startSingle(generate(seed, 0), Sensitivity::Med);
    Events all;
    for (uint32_t t = 0; t < 10000 && game.phase() != Phase::Done; t += kSimStepMs) {
      all.bits |= game.advance(kSimStepMs, tilt(kFullTilt)).bits;
    }
    std::snprintf(gMessage, sizeof(gMessage), "seed %u", static_cast<unsigned>(seed));
    TEST_ASSERT_TRUE_MESSAGE(game.phase() == Phase::Done, gMessage);
    TEST_ASSERT_TRUE_MESSAGE(all.has(Events::Kill), gMessage);
    TEST_ASSERT_FALSE_MESSAGE(all.has(Events::Death), gMessage);
  }
}

void test_hazards_bite_a_careless_player() {
  // The solvability check above means nothing if the corridors are harmless:
  // a player who only holds full tilt (no poke, no waiting for lava) must die
  // in a good share of the later corridors, and never finish by standing still.
  int died = 0;
  int total = 0;
  for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
    for (uint8_t k = 1; k < kCorridors; ++k) {
      Game game;
      game.startSingle(generate(seed, k), Sensitivity::Med);
      Events all;
      for (uint32_t t = 0; t < 10000 && game.phase() != Phase::Done && !all.has(Events::Death);
           t += kSimStepMs) {
        all.bits |= game.advance(kSimStepMs, tilt(kFullTilt)).bits;
      }
      ++total;
      died += all.has(Events::Death) ? 1 : 0;

      Game idle;
      idle.startSingle(generate(seed, k), Sensitivity::Med);
      const Events waited = run(idle, 12000, tilt(0.0f));
      TEST_ASSERT_TRUE(waited.has(Events::Death));
      TEST_ASSERT_FALSE(waited.has(Events::Clear));
    }
  }
  std::printf("[barcrawl] careless full-tilt player died in %d of %d corridors 1-4 (%.1f%%)\n", died,
              total, 100.0 * died / total);
  TEST_ASSERT_TRUE_MESSAGE(died * 100 >= total * 25, "corridors are too easy to be a game");
}

void test_bot_finishes_whole_runs_and_runs_repeat() {
  const Bot bot;
  int runs = 0;
  int deathlessRuns = 0;
  uint32_t fastest = 0xFFFFFFFFu;
  uint32_t slowest = 0;
  for (int32_t day = 20800; day < 20800 + 366; ++day) {
    uint32_t firstTotal = 0;
    for (int pass = 0; pass < (day < 20810 ? 2 : 1); ++pass) {
      Game game;
      game.startRun(dailySeed(day), Sensitivity::Med);
      TEST_ASSERT_EQUAL_INT(kCorridorsPerRun, game.corridorsInRun());
      uint32_t simMs = 0;
      int clears = 0;
      bool done = false;
      while (!done && simMs < 5 * 45000) {
        const Events events = game.advance(kSimStepMs, bot.decide(game));
        clears += events.has(Events::Clear) ? 1 : 0;
        done = events.has(Events::RunDone);
        simMs += kSimStepMs;
      }
      TEST_ASSERT_TRUE(done);
      TEST_ASSERT_TRUE(game.phase() == Phase::Done);
      TEST_ASSERT_EQUAL_INT(kCorridorsPerRun, clears);
      TEST_ASSERT_EQUAL_INT(kCorridorsPerRun - 1, game.corridorIndex());
      // Score = play time + 3 s per death; the clock stands still otherwise.
      TEST_ASSERT_EQUAL_UINT32(game.playMs() + 3000u * game.deaths(), game.totalMs());
      // Nothing advances once the run is done.
      const uint32_t total = game.totalMs();
      game.advance(kSimStepMs, tilt(kFullTilt));
      TEST_ASSERT_EQUAL_UINT32(total, game.totalMs());
      if (pass == 0) {
        firstTotal = total;
        ++runs;
        deathlessRuns += game.deaths() == 0 ? 1 : 0;
        fastest = total < fastest ? total : fastest;
        slowest = total > slowest ? total : slowest;
      } else {
        TEST_ASSERT_EQUAL_UINT32(firstTotal, total);  // the same day replays identically
      }
    }
  }
  std::printf("[barcrawl] bot daily runs: %d days, %d deathless, %.1f to %.1f s\n", runs,
              deathlessRuns, fastest / 1000.0, slowest / 1000.0);
}

// ---------------------------------------------------------------------------
// Tilt curve
// ---------------------------------------------------------------------------

void test_tilt_curve() {
  const Sensitivity all[] = {Sensitivity::Low, Sensitivity::Med, Sensitivity::High};
  const float full[] = {0.48f, 0.38f, 0.28f};
  for (int s = 0; s < 3; ++s) {
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, full[s], tiltFullG(all[s]));
    // Zero inside the dead zone.
    for (float g = -kTiltDeadG; g <= kTiltDeadG; g += 0.005f) {
      TEST_ASSERT_EQUAL_FLOAT(0.0f, heroSpeedPxS(g, all[s]));
    }
    // Monotonic, mirrored by sign, never above the maximum.
    float previous = 0.0f;
    for (float g = 0.0f; g <= 1.2f; g += 0.004f) {
      const float speed = heroSpeedPxS(g, all[s]);
      TEST_ASSERT_TRUE(speed >= previous);
      TEST_ASSERT_TRUE(speed <= kHeroMaxSpeedPxS);
      TEST_ASSERT_FLOAT_WITHIN(0.0001f, -speed, heroSpeedPxS(-g, all[s]));
      previous = speed;
    }
    // Saturates at kTiltFullG and stays there.
    TEST_ASSERT_FLOAT_WITHIN(0.01f, kHeroMaxSpeedPxS, heroSpeedPxS(full[s], all[s]));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, kHeroMaxSpeedPxS, heroSpeedPxS(1.0f, all[s]));
    TEST_ASSERT_TRUE(heroSpeedPxS(full[s] - 0.03f, all[s]) < kHeroMaxSpeedPxS);
    TEST_ASSERT_TRUE(heroSpeedPxS(kTiltDeadG + 0.02f, all[s]) > 0.0f);
  }
  // More sensitive = faster at the same tilt.
  TEST_ASSERT_TRUE(heroSpeedPxS(0.2f, Sensitivity::High) > heroSpeedPxS(0.2f, Sensitivity::Med));
  TEST_ASSERT_TRUE(heroSpeedPxS(0.2f, Sensitivity::Med) > heroSpeedPxS(0.2f, Sensitivity::Low));
  // A bad sample must not move the hero.
  TEST_ASSERT_EQUAL_FLOAT(0.0f, heroSpeedPxS(NAN, Sensitivity::Med));
  // Out-of-range pref values fall back to Med.
  TEST_ASSERT_TRUE(sensitivityFromIndex(7) == Sensitivity::Med);
  TEST_ASSERT_TRUE(sensitivityFromIndex(2) == Sensitivity::High);
}

void test_tilt_sign_in_both_landscape_orientations() {
  // Raw IMU X of +0.3 g: downhill is +x in LandscapeFlipped and -x in Landscape.
  const float ax = 0.3f;
  const float flipped = lab::core::longAxisG(ax, true, false);
  const float normal = lab::core::longAxisG(ax, false, false);
  TEST_ASSERT_EQUAL_INT(1, lab::core::longAxisSign(true, false));
  TEST_ASSERT_EQUAL_INT(-1, lab::core::longAxisSign(false, false));
  TEST_ASSERT_TRUE(heroSpeedPxS(flipped, Sensitivity::Med) > 0.0f);
  TEST_ASSERT_TRUE(heroSpeedPxS(normal, Sensitivity::Med) < 0.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, -heroSpeedPxS(flipped, Sensitivity::Med),
                           heroSpeedPxS(normal, Sensitivity::Med));
  // The Motion check correction (lab_xflip) reverses both.
  TEST_ASSERT_TRUE(heroSpeedPxS(lab::core::longAxisG(ax, true, true), Sensitivity::Med) < 0.0f);
  TEST_ASSERT_TRUE(heroSpeedPxS(lab::core::longAxisG(ax, false, true), Sensitivity::Med) > 0.0f);

  // And in the game: tilt toward +x moves the hero toward the exit.
  Game game;
  game.startSingle(calmCorridor(), Sensitivity::Med);
  const float start = game.hero().x;
  run(game, 200, tilt(flipped));
  TEST_ASSERT_TRUE(game.hero().x > start);
  run(game, 400, tilt(normal));
  TEST_ASSERT_TRUE(game.hero().x < start);
}

void test_hero_starts_at_start_and_clears_at_exit() {
  Game game;
  game.startSingle(calmCorridor(), Sensitivity::Med);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, static_cast<float>(kStartX), game.hero().center());
  TEST_ASSERT_EQUAL_INT(kHeroW, game.hero().w);
  // 534 px at 300 px/s.
  const Events events = run(game, 1800, tilt(kFullTilt));
  TEST_ASSERT_TRUE(events.has(Events::Clear));
  TEST_ASSERT_FALSE(events.has(Events::Death));
  // The 500 ms wipe, then the (single-corridor) run is done.
  TEST_ASSERT_TRUE(run(game, 600, tilt(0.0f)).has(Events::RunDone));
  TEST_ASSERT_TRUE(game.phase() == Phase::Done);
  // The clock stood still during the wipe.
  TEST_ASSERT_TRUE(game.totalMs() <= 1800);
  // He cannot leave the bar at the far left either.
  game.startSingle(calmCorridor(), Sensitivity::Med);
  run(game, 1000, tilt(-kFullTilt));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, game.hero().x);
}

// ---------------------------------------------------------------------------
// Boulder
// ---------------------------------------------------------------------------

void test_boulder_blocks_and_is_pushed_at_0_6x() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Boulder, 100, kBoulderW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  const Entity *boulder = findKind(game, EntityKind::Boulder);
  TEST_ASSERT_NOT_NULL(boulder);

  // Free running first, then contact; he never gets through it.
  bool pushed = false;
  for (int step = 0; step < 100; ++step) {
    game.advance(kSimStepMs, tilt(kFullTilt));
    TEST_ASSERT_TRUE(game.hero().right() <= boulder->x + 0.001f);
    pushed = pushed || game.heroPushing();
  }
  TEST_ASSERT_TRUE(pushed);
  TEST_ASSERT_TRUE(game.heroPushing());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, boulder->x, game.hero().right());

  // While pushing, both move at 0.6 x 300 = 180 px/s.
  const float heroBefore = game.hero().x;
  const float boulderBefore = boulder->x;
  run(game, 500, tilt(kFullTilt));
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 0.6f * 300.0f * 0.5f, game.hero().x - heroBefore);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 0.6f * 300.0f * 0.5f, boulder->x - boulderBefore);

  // Tilted back, the boulder rolls after him at 0.6x and never moves him.
  const float heroTurn = game.hero().x;
  const float boulderTurn = boulder->x;
  run(game, 300, tilt(-kFullTilt));
  TEST_ASSERT_FLOAT_WITHIN(0.5f, -300.0f * 0.3f, game.hero().x - heroTurn);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, -0.6f * 300.0f * 0.3f, boulder->x - boulderTurn);

  // Against the left wall the boulder stops at his back instead of crushing him.
  const Events events = run(game, 3000, tilt(-kFullTilt));
  TEST_ASSERT_FALSE(events.has(Events::Death));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, game.hero().x);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, game.hero().right(), boulder->x);
}

void test_boulder_crushes_a_walker() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Boulder, 140, kBoulderW);
  add(corridor, HazardKind::Walker, 330, kWalkerW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  Events all;
  for (int step = 0; step < 300 && !all.has(Events::Kill); ++step) {
    all.bits |= game.advance(kSimStepMs, tilt(kFullTilt)).bits;
  }
  TEST_ASSERT_TRUE(all.has(Events::Kill));
  TEST_ASSERT_FALSE(all.has(Events::Death));
  TEST_ASSERT_FALSE(all.has(Events::Poke));
  TEST_ASSERT_FALSE(findKind(game, EntityKind::Walker)->alive);
  TEST_ASSERT_TRUE(findKind(game, EntityKind::Boulder)->alive);
  TEST_ASSERT_TRUE(game.killMarkMs() > 0);  // the kill's visual twin
}

void test_boulder_melts_only_in_live_lava() {
  // Lava is off for the first 1500 ms: a boulder parked in it survives.
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Lava, 200, 56, 0);
  add(corridor, HazardKind::Boulder, 218, kBoulderW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  Events events = run(game, 1890, tilt(0.0f));
  TEST_ASSERT_FALSE(events.has(Events::Melt));
  TEST_ASSERT_TRUE(findKind(game, EntityKind::Boulder)->alive);
  // The moment it goes live the boulder is gone.
  events = run(game, 30, tilt(0.0f));
  TEST_ASSERT_TRUE(events.has(Events::Melt));
  TEST_ASSERT_FALSE(findKind(game, EntityKind::Boulder)->alive);

  // A boulder beside the lava, not in it, does not melt.
  Corridor beside = calmCorridor();
  add(beside, HazardKind::Lava, 200, 56, 1900);  // live from the start
  add(beside, HazardKind::Boulder, 300, kBoulderW);
  game.startSingle(beside, Sensitivity::Med);
  TEST_ASSERT_FALSE(run(game, 500, tilt(0.0f)).has(Events::Melt));
  TEST_ASSERT_TRUE(findKind(game, EntityKind::Boulder)->alive);
}

void test_boulder_vanishes_at_the_exit() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Boulder, 500, kBoulderW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  Events all;
  bool vanishedBeforeClear = false;
  for (int step = 0; step < 600 && !all.has(Events::Clear); ++step) {
    const Events events = game.advance(kSimStepMs, tilt(kFullTilt));
    const Entity *boulder = findKind(game, EntityKind::Boulder);
    if (boulder->alive) {
      TEST_ASSERT_TRUE(boulder->right() < static_cast<float>(kExitX));
    } else if (!events.has(Events::Clear)) {
      vanishedBeforeClear = true;
    }
    all.bits |= events.bits;
  }
  // It never blocks the gate: the hero pushes it there and walks through.
  TEST_ASSERT_TRUE(vanishedBeforeClear);
  TEST_ASSERT_TRUE(all.has(Events::Clear));
  TEST_ASSERT_FALSE(all.has(Events::Death));
  TEST_ASSERT_FALSE(all.has(Events::Melt));
}

// ---------------------------------------------------------------------------
// Collapse, lava, walkers
// ---------------------------------------------------------------------------

void test_collapse_kills_a_hero_that_never_moves() {
  Game game;
  game.startSingle(emptyCorridor(0), Sensitivity::Med);
  // Nothing before the wall starts.
  TEST_ASSERT_FALSE(run(game, kCollapseStartMs, tilt(0.0f)).has(Events::Death));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, game.collapseX());
  // Hero's left edge is at 51 px; the wall does 24 px/s from 2.5 s: about 4.6 s.
  uint32_t t = kCollapseStartMs;
  Events all;
  while (!all.has(Events::Death) && t < 20000) {
    all.bits |= game.advance(kSimStepMs, tilt(0.0f)).bits;
    t += kSimStepMs;
  }
  TEST_ASSERT_TRUE(all.has(Events::Death));
  TEST_ASSERT_TRUE(game.lastDeathCause() == DeathCause::Collapse);
  TEST_ASSERT_UINT32_WITHIN(60, 2500 + 51 * 1000 / 24, t);

  // Later corridors collapse faster.
  Game later;
  later.startSingle(emptyCorridor(4), Sensitivity::Med);
  run(later, 3500, tilt(0.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 1.0f * 36.0f, later.collapseX());

  // A hero who keeps moving is never caught.
  game.startSingle(emptyCorridor(4), Sensitivity::Med);
  const Events moving = run(game, 1800, tilt(kFullTilt));
  TEST_ASSERT_TRUE(moving.has(Events::Clear));
  TEST_ASSERT_FALSE(moving.has(Events::Death));
}

void test_lava_kills_only_in_the_on_phase() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Lava, 100, 56, 0);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  game.heroForTest().x = 120.0f;  // standing in it
  // Off (1500 ms) and warn (400 ms) are harmless.
  for (uint32_t t = 0; t < 1890; t += kSimStepMs) {
    TEST_ASSERT_FALSE(game.advance(kSimStepMs, tilt(0.0f)).has(Events::Death));
    const LavaState state = game.lavaPhase(*findKind(game, EntityKind::Lava)).state;
    TEST_ASSERT_TRUE(state != LavaState::Live);
  }
  // Live: dead at once.
  TEST_ASSERT_TRUE(run(game, 30, tilt(0.0f)).has(Events::Death));
  TEST_ASSERT_TRUE(game.lastDeathCause() == DeathCause::Lava);

  // Standing beside live lava is safe; one pixel of overlap is not.
  Corridor live = calmCorridor();
  add(live, HazardKind::Lava, 100, 56, 1900);
  game.startSingle(live, Sensitivity::Med);
  game.heroForTest().x = 100.0f - kHeroW;
  TEST_ASSERT_FALSE(run(game, 200, tilt(0.0f)).has(Events::Death));
  game.heroForTest().x = 101.0f - kHeroW;
  TEST_ASSERT_TRUE(run(game, 20, tilt(0.0f)).has(Events::Death));

  // The widest lava the generator may make can be crossed in one off phase
  // even while pushing a boulder (the rule behind kLavaCrossMarginPx).
  for (uint8_t k = 0; k < 8; ++k) {
    const Corridor c = emptyCorridor(k);
    const float crossPx = static_cast<float>(lavaMaxWidthFor(c.lavaOffMs) + kHeroW);
    TEST_ASSERT_TRUE(crossPx / (kPushSpeedFactor * kHeroMaxSpeedPxS) * 1000.0f < c.lavaOffMs);
  }
}

void test_walker_idles_then_charges_and_kills_on_touch() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Walker, 400, kWalkerW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  const Entity *walker = findKind(game, EntityKind::Walker);
  // Out of range it wiggles within +/-12 px of its spawn.
  for (int step = 0; step < 400; ++step) {
    game.advance(kSimStepMs, tilt(0.0f));
    TEST_ASSERT_FALSE(walker->charging);
    TEST_ASSERT_TRUE(std::fabs(walker->x - 400.0f) <= kWalkerIdleWigglePx + 0.5f);
  }
  // Inside 140 px it charges at 40 px/s (corridor 0).
  game.heroForTest().x = walker->center() - 100.0f - kHeroW * 0.5f;
  const float before = walker->x;
  TEST_ASSERT_FALSE(run(game, 1000, tilt(0.0f)).has(Events::Death));
  TEST_ASSERT_TRUE(walker->charging);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, -40.0f, walker->x - before);
  // And touching it is death.
  const Events events = run(game, 2000, tilt(0.0f));
  TEST_ASSERT_TRUE(events.has(Events::Death));
  TEST_ASSERT_TRUE(game.lastDeathCause() == DeathCause::Walker);
}

// ---------------------------------------------------------------------------
// Poke and quake
// ---------------------------------------------------------------------------

void test_poke_reach_and_cooldown() {
  // Walkers that stand still (speed 0), one just inside reach and one just outside.
  Corridor corridor = calmCorridor();
  corridor.walkerSpeedPxS = 0.0f;
  const int heroCenter = 300;
  add(corridor, HazardKind::Walker, heroCenter + kPokeReachPx - kWalkerW / 2, kWalkerW);      // 34 px
  add(corridor, HazardKind::Walker, heroCenter - kPokeReachPx - 3 - kWalkerW / 2, kWalkerW);  // 37 px
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  game.heroForTest().x = heroCenter - kHeroW * 0.5f;
  TEST_ASSERT_TRUE(game.pokeReady());

  Inputs poke;
  poke.poke = true;
  Events events = game.advance(kSimStepMs, poke);
  TEST_ASSERT_TRUE(events.has(Events::Poke));
  TEST_ASSERT_TRUE(events.has(Events::Kill));
  TEST_ASSERT_TRUE(game.pokeActive());
  TEST_ASSERT_FALSE(game.pokeReady());
  const Entity *outside = findKind(game, EntityKind::Walker, 0);  // sorted by x: the left one
  const Entity *inside = findKind(game, EntityKind::Walker, 1);
  TEST_ASSERT_FALSE(inside->alive);
  TEST_ASSERT_TRUE(outside->alive);

  // The poke stays live for 120 ms.
  run(game, kPokeMs - 2 * kSimStepMs, tilt(0.0f));
  TEST_ASSERT_TRUE(game.pokeActive());
  run(game, 2 * kSimStepMs, tilt(0.0f));
  TEST_ASSERT_FALSE(game.pokeActive());

  // Cooldown 250 ms from the poke: taps before that do nothing.
  events = game.advance(kSimStepMs, poke);  // 130 ms after the first
  TEST_ASSERT_FALSE(events.has(Events::Poke));
  run(game, 100, tilt(0.0f));
  events = game.advance(kSimStepMs, poke);  // 240 ms
  TEST_ASSERT_FALSE(events.has(Events::Poke));
  events = game.advance(kSimStepMs, poke);  // 250 ms
  TEST_ASSERT_TRUE(events.has(Events::Poke));
  TEST_ASSERT_FALSE(events.has(Events::Kill));  // 37 px is out of reach
  TEST_ASSERT_TRUE(outside->alive);
}

void test_poke_does_not_freeze_the_hero_and_catches_a_charging_walker() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Walker, 250, kWalkerW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  const Entity *walker = findKind(game, EntityKind::Walker);
  // Run at it and poke once it is 60 px away: it walks into the live poke.
  Events all;
  bool poked = false;
  for (int step = 0; step < 200 && walker->alive; ++step) {
    Inputs inputs = tilt(kFullTilt);
    if (!poked && walker->center() - game.hero().center() < 60.0f) {
      inputs.poke = true;
      poked = true;
      const float before = game.hero().x;
      all.bits |= game.advance(kSimStepMs, inputs).bits;
      TEST_ASSERT_FLOAT_WITHIN(0.01f, 300.0f * kStepS, game.hero().x - before);  // still running
      continue;
    }
    all.bits |= game.advance(kSimStepMs, inputs).bits;
  }
  TEST_ASSERT_TRUE(poked);
  TEST_ASSERT_TRUE(all.has(Events::Kill));
  TEST_ASSERT_FALSE(all.has(Events::Death));
}

void test_quake_needs_full_charge_stuns_all_and_kills_within_90() {
  Corridor corridor = calmCorridor();
  const int heroCenter = kStartX;
  add(corridor, HazardKind::Walker, heroCenter + 85 - kWalkerW / 2, kWalkerW);   // inside 90 px
  add(corridor, HazardKind::Walker, heroCenter + 120 - kWalkerW / 2, kWalkerW);  // in aggro, outside 90
  add(corridor, HazardKind::Walker, heroCenter + 400 - kWalkerW / 2, kWalkerW);  // far away
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  TEST_ASSERT_TRUE(game.quakeReady());  // a run starts charged

  Inputs quake;
  quake.quake = true;
  Events events = game.advance(kSimStepMs, quake);
  TEST_ASSERT_TRUE(events.has(Events::Quake));
  TEST_ASSERT_TRUE(events.has(Events::Kill));
  TEST_ASSERT_FALSE(events.has(Events::QuakeDenied));
  TEST_ASSERT_TRUE(game.quakeFlashMs() > 0);  // the quake's visual twin
  const Entity *near = findKind(game, EntityKind::Walker, 0);
  const Entity *mid = findKind(game, EntityKind::Walker, 1);
  const Entity *far = findKind(game, EntityKind::Walker, 2);
  TEST_ASSERT_FALSE(near->alive);
  TEST_ASSERT_TRUE(mid->alive);
  TEST_ASSERT_TRUE(far->alive);
  TEST_ASSERT_TRUE(mid->stunMs > 0 && far->stunMs > 0);

  // Stunned walkers hold still for 2000 ms, then the one in aggro range charges again.
  const float midX = mid->x;
  const float farX = far->x;
  run(game, kQuakeStunMs - 20, tilt(0.0f));
  TEST_ASSERT_EQUAL_FLOAT(midX, mid->x);
  TEST_ASSERT_EQUAL_FLOAT(farX, far->x);
  run(game, 300, tilt(0.0f));
  TEST_ASSERT_TRUE(mid->x < midX);

  // No charge, no quake: a second shake is refused until 7000 ms have passed.
  game.startSingle(corridor, Sensitivity::Med);
  game.advance(kSimStepMs, quake);
  TEST_ASSERT_FALSE(game.quakeReady());
  findKindForTest(game, EntityKind::Walker, 1)->alive = false;  // keep the hero alive while waiting
  events = run(game, 3000, quake);
  TEST_ASSERT_TRUE(events.has(Events::QuakeDenied));
  TEST_ASSERT_FALSE(events.has(Events::Quake));
  run(game, kQuakeRechargeMs - 3000 - 2 * kSimStepMs, tilt(0.0f));
  TEST_ASSERT_FALSE(game.quakeReady());
  run(game, 2 * kSimStepMs, tilt(0.0f));
  TEST_ASSERT_TRUE(game.quakeReady());
  events = game.advance(kSimStepMs, quake);
  TEST_ASSERT_TRUE(events.has(Events::Quake));
}

// ---------------------------------------------------------------------------
// Shake handling
// ---------------------------------------------------------------------------

void test_suspect_freeze_and_rewind_restore_the_pre_shake_position() {
  Game game;
  game.startSingle(calmCorridor(), Sensitivity::Med);
  run(game, 300, tilt(kFullTilt));
  const float preShake = game.hero().x;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, kStartX - kHeroW * 0.5f + 90.0f, preShake);

  // A shake starts: the tilt reading still says "run", but he is held.
  Inputs shaking = tilt(kFullTilt);
  shaking.suspect = true;
  run(game, kSuspectFreezeMs, shaking);
  TEST_ASSERT_TRUE(game.heroFrozen());
  TEST_ASSERT_EQUAL_FLOAT(preShake, game.hero().x);

  // The freeze is capped at 200 ms; after that the shake walks him along.
  run(game, 100, shaking);
  TEST_ASSERT_FALSE(game.heroFrozen());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, preShake + 30.0f, game.hero().x);

  // The shake is confirmed: 150 ms back is inside the freeze, i.e. the
  // pre-shake position.
  Inputs confirmed = shaking;
  confirmed.quake = true;
  confirmed.tiltG = 0.0f;
  const Events events = game.advance(kSimStepMs, confirmed);
  TEST_ASSERT_TRUE(events.has(Events::Rewind));
  TEST_ASSERT_TRUE(events.has(Events::Quake));
  TEST_ASSERT_EQUAL_FLOAT(preShake, game.hero().x);

  // Uncharged shakes are rewound as well: the walk was just as unintended.
  run(game, 500, tilt(0.0f));
  TEST_ASSERT_FALSE(game.quakeReady());
  const float before = game.hero().x;
  run(game, 100, tilt(kFullTilt));
  Inputs again = tilt(0.0f);
  again.quake = true;
  const Events denied = game.advance(kSimStepMs, again);
  TEST_ASSERT_TRUE(denied.has(Events::QuakeDenied));
  TEST_ASSERT_TRUE(denied.has(Events::Rewind));
  TEST_ASSERT_EQUAL_FLOAT(before, game.hero().x);
}

void test_unconfirmed_suspect_costs_only_the_short_freeze() {
  Game game;
  game.startSingle(calmCorridor(), Sensitivity::Med);
  const float start = game.hero().x;
  // An 80 ms bump (suspect, never confirmed) in the middle of 400 ms of running.
  run(game, 100, tilt(kFullTilt));
  Inputs bump = tilt(kFullTilt);
  bump.suspect = true;
  Events events = run(game, 80, bump);
  events.bits |= run(game, 220, tilt(kFullTilt)).bits;
  TEST_ASSERT_FALSE(events.has(Events::Rewind));
  TEST_ASSERT_FALSE(events.has(Events::Quake));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, start + 300.0f * 0.32f, game.hero().x);  // lost 80 ms, nothing else

  // Boulders roll with the same (untrusted) tilt, so they are held too.
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Boulder, 300, kBoulderW);
  game.startSingle(corridor, Sensitivity::Med);
  run(game, 100, bump);
  TEST_ASSERT_EQUAL_FLOAT(300.0f, findKind(game, EntityKind::Boulder)->x);
}

void test_rewind_never_puts_the_hero_somewhere_deadly() {
  // He walked out of a lava that has gone live since: a shake must not put him back.
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Lava, 100, 60, 1700);  // warn, live after 200 ms
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  game.heroForTest().x = 105.0f;
  // 200 ms at 300 px/s: out the far side just as it goes live. 150 ms ago he
  // was still in the middle of it.
  Events events = run(game, 210, tilt(kFullTilt));
  TEST_ASSERT_FALSE(events.has(Events::Death));
  TEST_ASSERT_TRUE(game.hero().x >= 160.0f);
  TEST_ASSERT_TRUE(game.lavaPhase(*findKind(game, EntityKind::Lava)).state == LavaState::Live);
  const float safe = game.hero().x;
  Inputs quake;
  quake.quake = true;
  events = game.advance(kSimStepMs, quake);
  TEST_ASSERT_FALSE(events.has(Events::Rewind));
  TEST_ASSERT_FALSE(events.has(Events::Death));
  TEST_ASSERT_EQUAL_FLOAT(safe, game.hero().x);
}

void test_quake_shake_config_rejects_steering_and_accepts_a_flick() {
  using lab::core::ShakeDetector;
  constexpr float kPi = 3.14159265f;
  constexpr uint32_t kSampleMs = 8;
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.6f, kQuakeShake.peakG);
  TEST_ASSERT_EQUAL_INT(3, kQuakeShake.crossings);
  TEST_ASSERT_EQUAL_INT(40, kQuakeShake.minGapMs);
  TEST_ASSERT_EQUAL_INT(200, kQuakeShake.maxGapMs);
  TEST_ASSERT_EQUAL_INT(500, kQuakeShake.windowMs);
  TEST_ASSERT_EQUAL_INT(800, kQuakeShake.refractoryMs);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.3f, kQuakeShake.suspectG);

  // Steering: full-lock tilt reversals (+/-0.5 g on the long axis, 150 ms
  // each) every 600 ms. One reversal is at most two alternating crossings.
  {
    ShakeDetector detector(kQuakeShake);
    uint32_t t = 0;
    for (; t < 1000; t += kSampleMs) {
      TEST_ASSERT_FALSE(feedQuakeDetector(detector, -0.5f, 0.0f, std::sqrt(1.0f - 0.25f), t));
    }
    float from = -0.5f;
    for (int reversal = 0; reversal < 8; ++reversal) {
      const float to = -from;
      for (uint32_t local = 0; local < 600; local += kSampleMs, t += kSampleMs) {
        const float progress = local >= 150 ? 1.0f : 0.5f - 0.5f * std::cos(kPi * local / 150.0f);
        const float ax = from + (to - from) * progress;
        TEST_ASSERT_FALSE_MESSAGE(
            feedQuakeDetector(detector, ax, 0.0f, std::sqrt(1.0f - ax * ax), t),
            "a tilt reversal fired the quake");
      }
      from = to;
    }
  }

  // An up-down flick: 5 Hz, 0.9 g, across the bar (Z), while tilted to run.
  {
    ShakeDetector detector(kQuakeShake);
    uint32_t t = 0;
    for (; t < 1000; t += kSampleMs) {
      feedQuakeDetector(detector, 0.3f, 0.0f, 0.95f, t);
    }
    bool fired = false;
    bool suspected = false;
    const uint32_t start = t;
    for (; t < start + 600 && !fired; t += kSampleMs) {
      const float flick = 0.9f * std::sin(2.0f * kPi * 5.0f * (t - start) / 1000.0f);
      fired = feedQuakeDetector(detector, 0.3f, 0.0f, 0.95f + flick, t);
      suspected = suspected || detector.suspect(t);
    }
    TEST_ASSERT_TRUE_MESSAGE(fired, "an up-down flick did not fire the quake");
    TEST_ASSERT_TRUE(suspected);  // and the hero was being held while it built up
    TEST_ASSERT_TRUE(t - start <= 500);
  }
}

// Steering must not even look like the start of a shake: suspect() holds the
// hero for up to kSuspectFreezeMs, and a hero that stalls on every dodge is a
// dead control. The detector therefore never sees the long axis.
void test_steering_never_trips_the_shake_suspect() {
  using lab::core::ShakeDetector;
  constexpr float kPi = 3.14159265f;
  constexpr uint32_t kSampleMs = 8;
  struct Steer {
    float fromG;
    float toG;
    uint32_t rampMs;
  };
  const Steer steers[] = {
      {0.0f, 0.5f, 200},   // darting across a lava the moment it goes low
      {0.0f, 0.38f, 120},  // level to Med full tilt
      {-0.5f, 0.5f, 150},  // full-lock reversals, fast to slow
      {-0.5f, 0.5f, 200},
      {-0.5f, 0.5f, 300},
      {-0.5f, 0.5f, 450},
      {-0.5f, 0.5f, 600},
  };
  // Held flat (gravity on Z) and held up to the face (gravity shared with Y),
  // with 0.1 g of 9 Hz hand tremor on every axis.
  for (float yShare : {0.0f, 0.7f}) {
    for (const Steer &steer : steers) {
      ShakeDetector mode(kQuakeShake);     // fed the way the mode feeds it
      ShakeDetector allAxes(kQuakeShake);  // fed all three axes, as it used to be
      int allAxesSuspectMs = 0;
      for (uint32_t t = 0; t < 2700; t += kSampleMs) {
        const uint32_t local = t < 1500 ? 0 : t - 1500;
        const float progress =
            local >= steer.rampMs ? 1.0f : 0.5f - 0.5f * std::cos(kPi * local / steer.rampMs);
        const float tremor = 0.1f * std::sin(2.0f * kPi * 9.0f * t / 1000.0f);
        const float along = steer.fromG + (steer.toG - steer.fromG) * progress;
        const float across = std::sqrt(1.0f - along * along);
        const float ax = along + tremor;
        const float ay = across * yShare + tremor * 0.5f;
        const float az = across * std::sqrt(1.0f - yShare * yShare) + tremor * 0.5f;

        std::snprintf(gMessage, sizeof(gMessage), "steer %.2f -> %.2f g in %lu ms, t %lu",
                      steer.fromG, steer.toG, static_cast<unsigned long>(steer.rampMs),
                      static_cast<unsigned long>(t));
        TEST_ASSERT_FALSE_MESSAGE(feedQuakeDetector(mode, ax, ay, az, t), gMessage);
        TEST_ASSERT_FALSE_MESSAGE(mode.suspect(t), gMessage);
        TEST_ASSERT_TRUE_MESSAGE(mode.lastHighPassG() < kQuakeShake.suspectG * 0.75f, gMessage);

        allAxes.feed(ax, ay, az, t);
        allAxesSuspectMs += allAxes.suspect(t) ? kSampleMs : 0;
      }
      // Why the long axis is left out: with it, every one of these froze the hero.
      TEST_ASSERT_TRUE_MESSAGE(allAxesSuspectMs >= 100, gMessage);
    }
  }

  // The flick still fires when the bar is held up to the face (across = Y).
  {
    ShakeDetector detector(kQuakeShake);
    uint32_t t = 0;
    for (; t < 1000; t += kSampleMs) {
      feedQuakeDetector(detector, 0.3f, 0.67f, 0.67f, t);
    }
    bool fired = false;
    const uint32_t start = t;
    for (; t < start + 600 && !fired; t += kSampleMs) {
      const float flick = 0.9f * std::sin(2.0f * kPi * 5.0f * (t - start) / 1000.0f);
      fired = feedQuakeDetector(detector, 0.3f, 0.67f + flick, 0.67f, t);
    }
    TEST_ASSERT_TRUE_MESSAGE(fired, "a flick across the bar (Y) did not fire the quake");
  }

  // An end-to-end shake is not a quake (the footer says "a flick").
  {
    ShakeDetector detector(kQuakeShake);
    for (uint32_t t = 0; t < 2000; t += kSampleMs) {
      const float shake = t < 1000 ? 0.0f : 0.9f * std::sin(2.0f * kPi * 5.0f * (t - 1000) / 1000.0f);
      TEST_ASSERT_FALSE_MESSAGE(feedQuakeDetector(detector, shake, 0.0f, 1.0f, t),
                                "an end-to-end shake fired the quake");
      TEST_ASSERT_FALSE(detector.suspect(t));
    }
  }
}

// ---------------------------------------------------------------------------
// Touch: slow taps, resting fingers
// ---------------------------------------------------------------------------

void test_poke_release_and_resting_finger() {
  using lab::core::TouchGesture;
  using lab::core::TouchTracker;
  // Above Input's own tap limit, or the slow-tap rule would add nothing.
  TEST_ASSERT_TRUE(kTouchRestMs > 300);

  // What Input calls a tap always pokes, even if the tracker missed the start.
  TEST_ASSERT_TRUE(isPokeRelease(true, TouchGesture{}));
  // Not a tap for Input (too slow), but the finger stayed put and lifted in time.
  TouchTracker tracker;
  tracker.start(300, 80, 1000);
  tracker.move(304, 84);
  TEST_ASSERT_TRUE(isPokeRelease(false, tracker.release(304, 84, 1000 + kTouchRestMs)));
  // One millisecond longer is a finger that rested: lifting it is not a poke.
  tracker.start(300, 80, 5000);
  TEST_ASSERT_FALSE(isPokeRelease(false, tracker.release(300, 80, 5000 + kTouchRestMs + 1)));
  // A quick swipe is not a poke.
  tracker.start(300, 80, 9000);
  TEST_ASSERT_FALSE(isPokeRelease(false, tracker.release(380, 80, 9100)));
  // A release nobody tracked is not a poke.
  TEST_ASSERT_FALSE(isPokeRelease(false, tracker.release(300, 80, 9200)));

  // The "lift your thumb" state: only while a contact has outlasted a tap.
  TEST_ASSERT_FALSE(touchRests(tracker, 20000));  // nothing down
  tracker.start(40, 90, 20000);
  TEST_ASSERT_FALSE(touchRests(tracker, 20000 + kTouchRestMs));  // could still be a tap
  TEST_ASSERT_TRUE(touchRests(tracker, 20000 + kTouchRestMs + 1));
  tracker.move(90, 95);  // a thumb that slides is still in the way
  TEST_ASSERT_TRUE(touchRests(tracker, 26000));
  tracker.release(90, 95, 26000);
  TEST_ASSERT_FALSE(touchRests(tracker, 26001));
  tracker.start(40, 90, 30000);
  tracker.cancel();  // the touch controller dropped out
  TEST_ASSERT_FALSE(touchRests(tracker, 40000));
}

// ---------------------------------------------------------------------------
// Unattended run
// ---------------------------------------------------------------------------

void test_idle_watch_pauses_a_run_nobody_is_playing() {
  constexpr uint32_t kFrame = 33;
  // Put down flat: the tilt sits inside the dead zone with a little noise.
  {
    IdleWatch watch;
    watch.reset(0.01f, 1000);
    uint32_t t = 1000;
    IdleVerdict verdict = IdleVerdict::Playing;
    for (; verdict == IdleVerdict::Playing && t < 1000 + 2 * kIdleStillMs; t += kFrame) {
      verdict = watch.update(0.01f + 0.01f * std::sin(t * 0.05f), t);
    }
    TEST_ASSERT_TRUE(verdict == IdleVerdict::Still);
    TEST_ASSERT_UINT32_WITHIN(2 * kFrame, 1000 + kIdleStillMs, t);
  }
  // Left on a sloping table: a steady tilt outside the dead zone is just as idle.
  {
    IdleWatch watch;
    watch.reset(0.2f, 0);
    TEST_ASSERT_TRUE(watch.update(0.2f, kIdleStillMs - 1) == IdleVerdict::Playing);
    TEST_ASSERT_TRUE(watch.update(0.2f, kIdleStillMs) == IdleVerdict::Still);
  }
  // A hand: the tilt keeps changing, corridors get cleared. Never idle.
  {
    IdleWatch watch;
    watch.reset(0.0f, 0);
    for (uint32_t t = 0; t < 10 * kIdleNoProgressMs; t += kFrame) {
      if (t % 30000 < kFrame) {
        watch.noteProgress(t);
      }
      const float tilt = 0.3f * std::sin(t * 0.002f);
      TEST_ASSERT_TRUE(watch.update(tilt, t) == IdleVerdict::Playing);
    }
  }
  // A slow, small wobble still counts once it adds up to kIdleTiltDeltaG.
  {
    IdleWatch watch;
    watch.reset(0.0f, 0);
    TEST_ASSERT_TRUE(watch.update(kIdleTiltDeltaG * 0.9f, kIdleStillMs - 100) == IdleVerdict::Playing);
    TEST_ASSERT_TRUE(watch.update(kIdleTiltDeltaG * 1.1f, kIdleStillMs - 50) == IdleVerdict::Playing);
    TEST_ASSERT_TRUE(watch.update(kIdleTiltDeltaG * 1.1f, kIdleStillMs + 50) == IdleVerdict::Playing);
  }
  // In a pocket: it moves all the time but never clears a corridor.
  {
    IdleWatch watch;
    watch.reset(0.0f, 0);
    uint32_t t = 0;
    IdleVerdict verdict = IdleVerdict::Playing;
    for (; verdict == IdleVerdict::Playing && t < 2 * kIdleNoProgressMs; t += kFrame) {
      verdict = watch.update(0.4f * std::sin(t * 0.003f), t);
    }
    TEST_ASSERT_TRUE(verdict == IdleVerdict::NoProgress);
    TEST_ASSERT_UINT32_WITHIN(2 * kFrame, kIdleNoProgressMs, t);
  }
  // A touch, a button or a flick restarts both clocks; so does resuming.
  {
    IdleWatch watch;
    watch.reset(0.0f, 0);
    watch.noteInput(kIdleStillMs - 1);
    TEST_ASSERT_TRUE(watch.update(0.0f, 2 * kIdleStillMs - 2) == IdleVerdict::Playing);
    TEST_ASSERT_TRUE(watch.update(0.0f, 2 * kIdleStillMs - 1) == IdleVerdict::Still);
    watch.reset(0.0f, 2 * kIdleStillMs);
    TEST_ASSERT_TRUE(watch.update(0.0f, 3 * kIdleStillMs - 1) == IdleVerdict::Playing);
  }
  // Across the millis() wrap.
  {
    IdleWatch watch;
    watch.reset(0.0f, 0xFFFFFF00u);
    TEST_ASSERT_TRUE(watch.update(0.0f, 0xFFFFFF00u + kIdleStillMs - 1) == IdleVerdict::Playing);
    TEST_ASSERT_TRUE(watch.update(0.0f, 0xFFFFFF00u + kIdleStillMs) == IdleVerdict::Still);
  }
  // The unattended run is bounded well inside a battery charge, and a real
  // run (the bot needs under 45 s a corridor) is never cut short.
  TEST_ASSERT_TRUE(kIdleStillMs >= 10000 && kIdleStillMs <= 60000);
  TEST_ASSERT_TRUE(kIdleNoProgressMs >= 90000 && kIdleNoProgressMs <= 300000);
  TEST_ASSERT_TRUE(kIdleTiltDeltaG < kTiltDeadG);
}

// ---------------------------------------------------------------------------
// Death, timing, pause
// ---------------------------------------------------------------------------

void test_death_adds_exactly_3000_ms_and_restarts_the_corridor() {
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Walker, 100, kWalkerW);  // 49 px away: it charges at once
  add(corridor, HazardKind::Boulder, 300, kBoulderW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);

  Events all;
  uint32_t beforeDeath = 0;
  while (!all.has(Events::Death)) {
    beforeDeath = game.totalMs();
    all.bits |= game.advance(kSimStepMs, tilt(0.0f)).bits;
    TEST_ASSERT_TRUE(game.totalMs() < 5000);
  }
  // The dying step itself is 10 ms of play; the penalty is exactly 3000 ms.
  TEST_ASSERT_EQUAL_UINT32(beforeDeath + kSimStepMs + 3000, game.totalMs());
  TEST_ASSERT_EQUAL_UINT32(3000, game.penaltyMs());
  TEST_ASSERT_EQUAL_INT(1, game.deaths());
  TEST_ASSERT_TRUE(game.phase() == Phase::Dying);

  // The clock stands still for the 700 ms burst, and input is ignored.
  const uint32_t atDeath = game.totalMs();
  Inputs mash = tilt(kFullTilt);
  mash.poke = true;
  Events burst = run(game, kDeathMs - kSimStepMs, mash);
  TEST_ASSERT_TRUE(game.phase() == Phase::Dying);
  TEST_ASSERT_EQUAL_UINT32(atDeath, game.totalMs());
  TEST_ASSERT_FALSE(burst.has(Events::Poke));

  // Then the same corridor restarts from the top: hero, walker and boulder back.
  game.advance(kSimStepMs, tilt(0.0f));
  TEST_ASSERT_TRUE(game.phase() == Phase::Playing);
  TEST_ASSERT_EQUAL_UINT32(atDeath, game.totalMs());
  TEST_ASSERT_EQUAL_UINT32(0, game.corridorMs());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, static_cast<float>(kStartX), game.hero().center());
  TEST_ASSERT_TRUE(findKind(game, EntityKind::Walker)->alive);
  TEST_ASSERT_EQUAL_FLOAT(100.0f, findKind(game, EntityKind::Walker)->x);
  TEST_ASSERT_EQUAL_FLOAT(300.0f, findKind(game, EntityKind::Boulder)->x);
  TEST_ASSERT_EQUAL_INT(0, game.corridorIndex());

  // No lives: dying again just costs another 3000 ms.
  all = Events{};
  while (!all.has(Events::Death)) {
    all.bits |= game.advance(kSimStepMs, tilt(0.0f)).bits;
  }
  TEST_ASSERT_EQUAL_UINT32(6000, game.penaltyMs());
  TEST_ASSERT_EQUAL_UINT32(game.playMs() + 6000, game.totalMs());
}

void test_long_frame_is_clamped_and_a_gap_pauses() {
  Game game;
  game.startSingle(calmCorridor(), Sensitivity::Med);
  const float start = game.hero().x;

  // 400 ms without an update (battery overlay, stalled read): nothing is
  // simulated and the game pauses itself.
  Events events = game.advance(400, tilt(kFullTilt));
  TEST_ASSERT_TRUE(events.has(Events::AutoPaused));
  TEST_ASSERT_TRUE(game.paused());
  TEST_ASSERT_EQUAL_UINT32(0, game.playMs());
  TEST_ASSERT_EQUAL_FLOAT(start, game.hero().x);
  // Paused means paused.
  events = run(game, 500, tilt(kFullTilt));
  TEST_ASSERT_EQUAL_UINT16(0, events.bits);
  TEST_ASSERT_EQUAL_UINT32(0, game.playMs());

  // A slow frame below the pause limit is clamped to 50 ms of simulation.
  game.setPaused(false);
  events = game.advance(120, tilt(kFullTilt));
  TEST_ASSERT_FALSE(events.has(Events::AutoPaused));
  TEST_ASSERT_EQUAL_UINT32(kMaxFrameDtMs, game.playMs());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, start + 300.0f * 0.05f, game.hero().x);
  events = game.advance(kAutoPauseGapMs, tilt(kFullTilt));  // exactly at the limit: still clamped
  TEST_ASSERT_FALSE(game.paused());
  TEST_ASSERT_EQUAL_UINT32(2 * kMaxFrameDtMs, game.playMs());

  // Fixed 10 ms steps: the same elapsed time gives the same result however
  // it is sliced into frames, and a tap in a frame too short to hold a step
  // is not lost.
  Game a;
  Game b;
  a.startSingle(calmCorridor(), Sensitivity::Med);
  b.startSingle(calmCorridor(), Sensitivity::Med);
  for (int i = 0; i < 100; ++i) {
    a.advance(33, tilt(0.2f));
  }
  for (int i = 0; i < 825; ++i) {
    b.advance(4, tilt(0.2f));
  }
  TEST_ASSERT_EQUAL_UINT32(a.playMs(), b.playMs());
  TEST_ASSERT_EQUAL_FLOAT(a.hero().x, b.hero().x);
  Inputs poke;
  poke.poke = true;
  Game c;
  c.startSingle(calmCorridor(), Sensitivity::Med);
  events = c.advance(4, poke);
  TEST_ASSERT_FALSE(events.has(Events::Poke));
  events = c.advance(4, tilt(0.0f));
  events.bits |= c.advance(4, tilt(0.0f)).bits;
  TEST_ASSERT_TRUE(events.has(Events::Poke));
}

// ---------------------------------------------------------------------------
// Daily loop and ghost
// ---------------------------------------------------------------------------

void test_daily_bookkeeping() {
  DailyState state;
  const int32_t monday = 20800;
  TEST_ASSERT_TRUE(dailyAvailable(state, monday));
  TEST_ASSERT_EQUAL_INT(0, currentStreak(state, monday));

  // First run of a day scores.
  DailyOutcome outcome = recordDailyRun(state, monday, 41200);
  TEST_ASSERT_TRUE(outcome.scored);
  TEST_ASSERT_TRUE(outcome.newBest);
  TEST_ASSERT_EQUAL_INT32(monday, state.day);
  TEST_ASSERT_EQUAL_UINT32(41200, state.dayMs);
  TEST_ASSERT_EQUAL_UINT16(1, state.streak);
  TEST_ASSERT_EQUAL_UINT32(41200, state.bestMs);

  // A second run the same day changes nothing, however fast.
  TEST_ASSERT_FALSE(dailyAvailable(state, monday));
  outcome = recordDailyRun(state, monday, 30000);
  TEST_ASSERT_FALSE(outcome.scored);
  TEST_ASSERT_FALSE(outcome.newBest);
  TEST_ASSERT_EQUAL_UINT32(41200, state.dayMs);
  TEST_ASSERT_EQUAL_UINT16(1, state.streak);
  TEST_ASSERT_EQUAL_UINT32(41200, state.bestMs);

  // Yesterday -> streak + 1. A slower run is scored but is not a new best.
  outcome = recordDailyRun(state, monday + 1, 45000);
  TEST_ASSERT_TRUE(outcome.scored);
  TEST_ASSERT_FALSE(outcome.newBest);
  TEST_ASSERT_EQUAL_UINT16(2, state.streak);
  TEST_ASSERT_EQUAL_UINT32(45000, state.dayMs);
  TEST_ASSERT_EQUAL_UINT32(41200, state.bestMs);
  outcome = recordDailyRun(state, monday + 2, 38900);
  TEST_ASSERT_TRUE(outcome.newBest);
  TEST_ASSERT_EQUAL_UINT16(3, state.streak);
  TEST_ASSERT_EQUAL_UINT32(38900, state.bestMs);
  TEST_ASSERT_EQUAL_INT(3, currentStreak(state, monday + 2));
  TEST_ASSERT_EQUAL_INT(3, currentStreak(state, monday + 3));  // still alive until that day ends
  TEST_ASSERT_EQUAL_INT(0, currentStreak(state, monday + 4));  // a day was missed

  // A gap -> streak restarts at 1; the best is kept.
  outcome = recordDailyRun(state, monday + 5, 50000);
  TEST_ASSERT_TRUE(outcome.scored);
  TEST_ASSERT_EQUAL_UINT16(1, state.streak);
  TEST_ASSERT_EQUAL_UINT32(38900, state.bestMs);

  // A clock set backwards is a different day, not a continued streak.
  outcome = recordDailyRun(state, monday, 40000);
  TEST_ASSERT_TRUE(outcome.scored);
  TEST_ASSERT_EQUAL_UINT16(1, state.streak);

  // No valid clock, no daily.
  TEST_ASSERT_FALSE(dailyAvailable(state, kNoDay));
  TEST_ASSERT_FALSE(recordDailyRun(state, kNoDay, 1000).scored);
}

// The local day moves back when the Lab's time zone is corrected (or after a
// flight west), and when Set clock fixes an RTC that ran ahead. A run stored
// a day or two "in the future" is still the scored one.
void test_daily_survives_the_day_number_going_back() {
  const int32_t day = 20800;
  DailyState state;
  state.day = day + 1;  // scored in the evening, stored under the UTC day
  state.dayMs = 41200;
  state.streak = 6;
  state.bestMs = 39000;

  // The zone is set: today is `day`. No second scored run, streak intact.
  TEST_ASSERT_FALSE(dailyAvailable(state, day));
  TEST_ASSERT_EQUAL_INT(6, currentStreak(state, day));
  const DailyOutcome outcome = recordDailyRun(state, day, 30000);
  TEST_ASSERT_FALSE(outcome.scored);
  TEST_ASSERT_FALSE(outcome.newBest);
  TEST_ASSERT_EQUAL_INT32(day + 1, state.day);
  TEST_ASSERT_EQUAL_UINT16(6, state.streak);
  TEST_ASSERT_EQUAL_UINT32(41200, state.dayMs);
  TEST_ASSERT_EQUAL_UINT32(39000, state.bestMs);

  // The stored day arrives: still that one run. The day after, the streak goes on.
  TEST_ASSERT_FALSE(dailyAvailable(state, day + 1));
  TEST_ASSERT_EQUAL_INT(6, currentStreak(state, day + 1));
  TEST_ASSERT_TRUE(dailyAvailable(state, day + 2));
  TEST_ASSERT_EQUAL_INT(6, currentStreak(state, day + 2));
  TEST_ASSERT_TRUE(recordDailyRun(state, day + 2, 40000).scored);
  TEST_ASSERT_EQUAL_UINT16(7, state.streak);

  // The widest zone change (UTC+14 to UTC-12) moves the day back by two.
  state.day = day + kMaxDaysAhead;
  TEST_ASSERT_FALSE(dailyAvailable(state, day));
  TEST_ASSERT_EQUAL_INT(7, currentStreak(state, day));

  // Further ahead than any zone change: the clock was wrong when it was
  // stored. It must not lock the daily until that date; the streak restarts.
  state.day = day + kMaxDaysAhead + 1;
  TEST_ASSERT_TRUE(dailyAvailable(state, day));
  TEST_ASSERT_EQUAL_INT(0, currentStreak(state, day));
  TEST_ASSERT_TRUE(recordDailyRun(state, day, 40000).scored);
  TEST_ASSERT_EQUAL_INT32(day, state.day);
  TEST_ASSERT_EQUAL_UINT16(1, state.streak);

  // Nothing stored yet is never "ahead", even on day 0.
  DailyState fresh;
  TEST_ASSERT_TRUE(dailyAvailable(fresh, 0));
  TEST_ASSERT_EQUAL_INT(0, currentStreak(fresh, 0));
}

void test_daily_and_practice_seeds() {
  // DAILY = localDayNumber * 16 + k.
  TEST_ASSERT_EQUAL_UINT32(20800u * 16u, dailySeed(20800));
  TEST_ASSERT_EQUAL_UINT32(16u, dailySeed(20801) - dailySeed(20800));
  // Practice seeds leave the corridor bits free and never collide with a day.
  for (uint32_t entropy = 0; entropy < 5000; entropy += 7) {
    const uint32_t seed = practiceSeed(entropy);
    TEST_ASSERT_EQUAL_UINT32(0, seed & 0xFu);
    TEST_ASSERT_TRUE(seed > dailySeed(100000));
  }
  TEST_ASSERT_TRUE(practiceSeed(1000) != practiceSeed(1001));
  // A run's corridor k is generate(base + k, k).
  Game game;
  game.startRun(dailySeed(20800), Sensitivity::Med);
  TEST_ASSERT_TRUE(sameCorridor(generate(dailySeed(20800), 0), game.corridor()));
}

void test_ghost_track() {
  static GhostTrack ghost;
  ghost.clear();
  float x = 0.0f;
  TEST_ASSERT_FALSE(ghost.lookup(0, 0, x));

  // Corridor 0 for 1 s moving right, then corridor 1.
  for (uint32_t ms = 0; ms < 1000; ms += 10) {
    ghost.record(ms, 0, 51.0f + ms * 0.3f);
  }
  for (uint32_t ms = 1000; ms < 2000; ms += 10) {
    ghost.record(ms, 1, 51.0f + (ms - 1000) * 0.1f);
  }
  TEST_ASSERT_EQUAL_INT(20, ghost.size());  // one sample per 100 ms
  TEST_ASSERT_TRUE(ghost.lookup(0, 0, x));
  TEST_ASSERT_FLOAT_WITHIN(0.6f, 51.0f, x);
  TEST_ASSERT_TRUE(ghost.lookup(550, 0, x));  // glides between samples
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 51.0f + 165.0f, x);
  TEST_ASSERT_FALSE(ghost.lookup(1500, 0, x));  // it is already in the next corridor
  TEST_ASSERT_TRUE(ghost.lookup(1500, 1, x));
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 101.0f, x);
  TEST_ASSERT_FALSE(ghost.lookup(5000, 1, x));  // its run was over

  // A run longer than the buffer stops recording instead of overflowing.
  ghost.clear();
  for (uint32_t ms = 0; ms < 200000; ms += 50) {
    ghost.record(ms, 4, 700.0f);
  }
  TEST_ASSERT_EQUAL_INT(kGhostMaxSamples, ghost.size());
  TEST_ASSERT_FALSE(ghost.lookup(kGhostMaxSamples * kGhostSampleMs, 4, x));
  TEST_ASSERT_TRUE(ghost.lookup(1000, 4, x));
  TEST_ASSERT_FLOAT_WITHIN(0.6f, 700.0f, x);
}

// ---------------------------------------------------------------------------
// Lane: identity by shape and height, never hue alone
// ---------------------------------------------------------------------------

namespace {

struct Silhouette {
  bool lit[kLaneH] = {};
  int count = 0;
  int top = kLaneH;  // first lit row

  bool operator==(const Silhouette &other) const {
    return std::memcmp(lit, other.lit, sizeof(lit)) == 0;
  }
};

// Everything that is not background is the same colour: the amber night
// theme taken to its limit.
LanePalette monochrome() {
  LanePalette palette;
  palette.background = 0;
  palette.flash = 0;
  palette.hero = palette.walker = palette.lava = palette.ember = palette.boulder = palette.gate =
      palette.collapse = palette.ghost = palette.bright = 1;
  return palette;
}

Silhouette columnOf(const Lane &lane, int x) {
  uint16_t pixels[kLaneH];
  lane.column(x, kLaneH, pixels);
  Silhouette silhouette;
  for (int row = 0; row < kLaneH; ++row) {
    silhouette.lit[row] = pixels[row] != 0;
    if (silhouette.lit[row]) {
      ++silhouette.count;
      silhouette.top = row < silhouette.top ? row : silhouette.top;
    }
  }
  return silhouette;
}

}  // namespace

void test_lane_codes_identity_by_shape_and_height() {
  // off lava | warn lava | live lava | boulder | walker, well apart.
  Corridor corridor = calmCorridor();
  add(corridor, HazardKind::Lava, 100, 40, 0);      // off
  add(corridor, HazardKind::Lava, 180, 40, 1500);   // warn
  add(corridor, HazardKind::Lava, 260, 40, 1900);   // live
  add(corridor, HazardKind::Boulder, 340, kBoulderW);
  add(corridor, HazardKind::Walker, 500, kWalkerW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  static Lane lane;
  lane.prepare(game, monochrome(), 0, true, 420.0f);

  const int heroLeft = kStartX - kHeroW / 2;
  const Silhouette empty = columnOf(lane, 80);
  const Silhouette heroBack = columnOf(lane, heroLeft);
  const Silhouette heroFront = columnOf(lane, heroLeft + kHeroW - 1);
  const Silhouette lavaOff = columnOf(lane, 120);
  const Silhouette lavaWarn = columnOf(lane, 200);
  const Silhouette lavaLive = columnOf(lane, 280);
  const Silhouette boulder = columnOf(lane, 350);
  const Silhouette boulderEdge = columnOf(lane, 340);
  const Silhouette walkerTall = columnOf(lane, 500);
  const Silhouette walkerShort = columnOf(lane, 504);
  const Silhouette gate = columnOf(lane, kExitX + 1);
  const Silhouette ghostEdge = columnOf(lane, 420);
  const Silhouette ghostInside = columnOf(lane, 425);

  // Empty floor: just the floor line.
  TEST_ASSERT_EQUAL_INT(kFloorPx, empty.count);
  // Hero: full-height slab, with a 2 px notch on the leading side.
  TEST_ASSERT_EQUAL_INT(kLaneH, heroBack.count);
  TEST_ASSERT_EQUAL_INT(kLaneH - 2, heroFront.count);
  TEST_ASSERT_FALSE(heroFront.lit[kHeroNotchRow]);
  // Walker: half height, saw-toothed, standing on the floor.
  TEST_ASSERT_EQUAL_INT(kLaneH / 2, walkerTall.count);
  TEST_ASSERT_EQUAL_INT(kLaneH / 2 - 4 * kWalkerToothStepPx, walkerShort.count);
  TEST_ASSERT_TRUE(walkerTall.lit[kLaneH - 1]);
  // Lava: 20% embers, 60% warn, 100% live.
  TEST_ASSERT_EQUAL_INT(kLaneH - kLaneH * 20 / 100, lavaOff.top);
  TEST_ASSERT_TRUE(lavaOff.count < kLaneH * 20 / 100);  // dithered, not solid
  TEST_ASSERT_EQUAL_INT(kLaneH - kLaneH * 60 / 100, lavaWarn.top);
  TEST_ASSERT_EQUAL_INT(kLaneH * 60 / 100, lavaWarn.count);
  TEST_ASSERT_TRUE(lavaLive.top <= 1);
  TEST_ASSERT_TRUE(lavaLive.count >= kLaneH * 80 / 100 && lavaLive.count < kLaneH);
  // Boulder: a block centred on the middle, clear of floor and ceiling.
  TEST_ASSERT_EQUAL_INT((kLaneH - kLaneH * kBoulderHeightPct / 100) / 2, boulder.top);
  TEST_ASSERT_EQUAL_INT(kLaneH * kBoulderHeightPct / 100 + kFloorPx, boulder.count);
  TEST_ASSERT_FALSE(boulder.lit[0]);
  TEST_ASSERT_FALSE(boulder.lit[kLaneH - kFloorPx - 1]);
  TEST_ASSERT_TRUE(boulderEdge.count < boulder.count);  // clipped corners
  // Exit: full-height dashes.
  TEST_ASSERT_TRUE(gate.lit[0]);
  TEST_ASSERT_TRUE(gate.count > kLaneH / 3 && gate.count < kLaneH * 2 / 3);
  // Ghost: a 2 px outline, hollow inside.
  TEST_ASSERT_EQUAL_INT(kLaneH, ghostEdge.count);
  TEST_ASSERT_EQUAL_INT(2 * kGhostOutlinePx, ghostInside.count);

  // With every colour identical, no two kinds draw the same column.
  const Silhouette *kinds[] = {&empty,    &heroBack, &heroFront, &lavaOff, &lavaWarn,
                               &lavaLive, &boulder,  &walkerTall, &gate,   &ghostInside};
  const int kindCount = static_cast<int>(sizeof(kinds) / sizeof(kinds[0]));
  for (int a = 0; a < kindCount; ++a) {
    for (int b = a + 1; b < kindCount; ++b) {
      std::snprintf(gMessage, sizeof(gMessage), "kinds %d and %d look the same", a, b);
      TEST_ASSERT_FALSE_MESSAGE(*kinds[a] == *kinds[b], gMessage);
    }
  }
  // Hero slab vs. live lava differ by more than the notch: lava has moving gaps.
  int differing = 0;
  for (int row = 0; row < kLaneH; ++row) {
    differing += heroBack.lit[row] != lavaLive.lit[row] ? 1 : 0;
  }
  TEST_ASSERT_TRUE(differing >= 8);

  // The warn lava flickers, the gate blinks.
  lane.prepare(game, monochrome(), kLavaFlickerMs, false, 0.0f);
  TEST_ASSERT_EQUAL_INT(kLaneH * 60 / 100 - kLavaFlickerPx, columnOf(lane, 200).count);
  lane.prepare(game, monochrome(), kGateBlinkMs, false, 0.0f);
  TEST_ASSERT_FALSE(columnOf(lane, kExitX + 1) == gate);
  TEST_ASSERT_EQUAL_INT(kFloorPx, columnOf(lane, 425).count);  // no ghost when not racing one
}

void test_lane_effects_have_visual_twins() {
  // A walker inside aggro range with speed 0 stands perfectly still; 94 px
  // away, so the quake below stuns it instead of killing it.
  Corridor corridor = emptyCorridor(0);
  corridor.walkerSpeedPxS = 0.0f;
  add(corridor, HazardKind::Walker, 150 - kWalkerW / 2, kWalkerW);
  Game game;
  game.startSingle(corridor, Sensitivity::Med);
  static Lane lane;
  LanePalette palette = monochrome();

  // Poke: a bright bracket at reach on both sides of the hero.
  Inputs poke;
  poke.poke = true;
  game.advance(kSimStepMs, poke);
  lane.prepare(game, palette, 0, false, 0.0f);
  const int center = kStartX;
  TEST_ASSERT_EQUAL_INT(kPokeBracketH + kFloorPx, columnOf(lane, center - kPokeReachPx).count);
  TEST_ASSERT_EQUAL_INT(kPokeBracketH + kFloorPx, columnOf(lane, center + kPokeReachPx - 1).count);
  TEST_ASSERT_EQUAL_INT(4 + kFloorPx, columnOf(lane, center - kPokeReachPx + 3).count);  // the arms
  run(game, kPokeMs + kSimStepMs, tilt(0.0f));
  lane.prepare(game, palette, 0, false, 0.0f);
  TEST_ASSERT_EQUAL_INT(kFloorPx, columnOf(lane, center - kPokeReachPx).count);

  // Quake: the whole lane background flashes; the stunned walker is squashed.
  palette.flash = 1;
  Inputs quake;
  quake.quake = true;
  game.advance(kSimStepMs, quake);
  lane.prepare(game, palette, 0, false, 0.0f);
  TEST_ASSERT_EQUAL_INT(kLaneH, columnOf(lane, 200).count);
  palette.flash = 0;
  run(game, kQuakeFlashMs + kSimStepMs, tilt(0.0f));
  lane.prepare(game, palette, 0, false, 0.0f);
  TEST_ASSERT_EQUAL_INT(kFloorPx, columnOf(lane, 200).count);
  TEST_ASSERT_EQUAL_INT(kLaneH / 4, columnOf(lane, 145).count);

  // Collapse: a hatch from the left edge with a solid leading edge.
  run(game, 3000, tilt(0.0f));
  const int wall = static_cast<int>(game.collapseX());
  TEST_ASSERT_TRUE(wall > 10);
  lane.prepare(game, palette, 0, false, 0.0f);
  const Silhouette hatch = columnOf(lane, 2);
  TEST_ASSERT_TRUE(hatch.count > kLaneH / 3 && hatch.count < kLaneH * 2 / 3);
  TEST_ASSERT_EQUAL_INT(kLaneH, columnOf(lane, wall - 1).count);
  TEST_ASSERT_EQUAL_INT(kFloorPx, columnOf(lane, wall + 3).count);

  // Death: the hero slab is replaced by a burst of particles.
  Events all;
  while (!all.has(Events::Death)) {
    all.bits |= game.advance(kSimStepMs, tilt(0.0f)).bits;
  }
  run(game, 200, tilt(0.0f));
  lane.prepare(game, palette, 0, false, 0.0f);
  int particlePixels = 0;
  for (int x = static_cast<int>(game.collapseX()) + 4; x < 140; ++x) {
    const Silhouette column = columnOf(lane, x);
    TEST_ASSERT_TRUE(column.count < kLaneH);  // no slab anywhere
    particlePixels += column.count - kFloorPx;
  }
  TEST_ASSERT_TRUE(particlePixels >= 9);

  // Clear: a curtain wipes in from the exit over 500 ms.
  game.startSingle(calmCorridor(), Sensitivity::Med);
  game.heroForTest().x = static_cast<float>(kExitX - 8);
  TEST_ASSERT_TRUE(run(game, 50, tilt(kFullTilt)).has(Events::Clear));
  run(game, 200, tilt(0.0f));
  lane.prepare(game, palette, 0, false, 0.0f);
  TEST_ASSERT_EQUAL_INT(0, columnOf(lane, kWorldW - 1).count);  // wiped
  TEST_ASSERT_EQUAL_INT(kFloorPx, columnOf(lane, 100).count);   // not yet
  // A short or odd column count never writes outside the buffer.
  uint16_t small[5] = {7, 7, 7, 7, 7};
  lane.column(100, 4, small);
  TEST_ASSERT_EQUAL_UINT16(7, small[4]);
  lane.column(100, 0, small);
  TEST_ASSERT_EQUAL_UINT16(7, small[4]);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_generator_rules_hold_for_2000_corridors);
  RUN_TEST(test_generator_same_seed_same_corridor);
  RUN_TEST(test_generator_rules_hold_for_real_seeds);
  RUN_TEST(test_difficulty_table);
  RUN_TEST(test_lava_cycle_is_off_warn_live);
  RUN_TEST(test_bot_finishes_every_generated_corridor);
  RUN_TEST(test_corridor_zero_teaches_push_and_crush);
  RUN_TEST(test_hazards_bite_a_careless_player);
  RUN_TEST(test_bot_finishes_whole_runs_and_runs_repeat);
  RUN_TEST(test_tilt_curve);
  RUN_TEST(test_tilt_sign_in_both_landscape_orientations);
  RUN_TEST(test_hero_starts_at_start_and_clears_at_exit);
  RUN_TEST(test_boulder_blocks_and_is_pushed_at_0_6x);
  RUN_TEST(test_boulder_crushes_a_walker);
  RUN_TEST(test_boulder_melts_only_in_live_lava);
  RUN_TEST(test_boulder_vanishes_at_the_exit);
  RUN_TEST(test_collapse_kills_a_hero_that_never_moves);
  RUN_TEST(test_lava_kills_only_in_the_on_phase);
  RUN_TEST(test_walker_idles_then_charges_and_kills_on_touch);
  RUN_TEST(test_poke_reach_and_cooldown);
  RUN_TEST(test_poke_does_not_freeze_the_hero_and_catches_a_charging_walker);
  RUN_TEST(test_quake_needs_full_charge_stuns_all_and_kills_within_90);
  RUN_TEST(test_suspect_freeze_and_rewind_restore_the_pre_shake_position);
  RUN_TEST(test_unconfirmed_suspect_costs_only_the_short_freeze);
  RUN_TEST(test_rewind_never_puts_the_hero_somewhere_deadly);
  RUN_TEST(test_quake_shake_config_rejects_steering_and_accepts_a_flick);
  RUN_TEST(test_steering_never_trips_the_shake_suspect);
  RUN_TEST(test_poke_release_and_resting_finger);
  RUN_TEST(test_idle_watch_pauses_a_run_nobody_is_playing);
  RUN_TEST(test_death_adds_exactly_3000_ms_and_restarts_the_corridor);
  RUN_TEST(test_long_frame_is_clamped_and_a_gap_pauses);
  RUN_TEST(test_daily_bookkeeping);
  RUN_TEST(test_daily_survives_the_day_number_going_back);
  RUN_TEST(test_daily_and_practice_seeds);
  RUN_TEST(test_ghost_track);
  RUN_TEST(test_lane_codes_identity_by_shape_and_height);
  RUN_TEST(test_lane_effects_have_visual_twins);
  return UNITY_END();
}
