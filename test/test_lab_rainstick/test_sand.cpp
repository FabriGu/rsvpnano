#include "RainstickTestSupport.h"

// The sand simulation, its fixed-rate clock and the column raster.

namespace rainstick_test {

namespace {

void test_layout_matches_spec() {
  Bench bench;
  assertConsistent(bench.sim);

  int pegs = 0;
  for (int x = 0; x < kCols; ++x) {
    for (int y = 1; y < kRows - 1; ++y) {
      if (!SandSim::pegAt(x, y)) {
        continue;
      }
      ++pegs;
      TEST_ASSERT_TRUE_MESSAGE(x >= kPegEndMarginCols && x < kCols - kPegEndMarginCols, "peg in an end margin");
      TEST_ASSERT_EQUAL_INT(0, x % kPegSpacingX);
      // Staggered: the neighbouring peg column has no peg in this row.
      TEST_ASSERT_FALSE(SandSim::pegAt(x + kPegSpacingX, y));
      // Lattice: the next peg in this column is kPegSpacingY away.
      TEST_ASSERT_FALSE(SandSim::pegAt(x, y + 1));
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(400, pegs);

  // Packed column by column against x = 0.
  int maxX = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    maxX = bench.sim.grain(i).x > maxX ? bench.sim.grain(i).x : maxX;
  }
  TEST_ASSERT_LESS_THAN_INT(32, maxX);
  for (int y = 1; y < kRows - 1; ++y) {
    TEST_ASSERT_TRUE(isGrainCell(bench.sim.cell(0, y)));
  }
  TEST_ASSERT_EQUAL_INT(0, bench.sim.mobileCount());
}

void test_conservation_and_exclusion_over_scripted_trace() {
  Bench bench;
  DamWatch dam;
  uint32_t totalImpacts = 0;

  for (int step = 0; step < 5000; ++step) {
    // Tilt script: pour, rest, pour back, then a slow rocking motion.
    float g;
    if (step < 700) {
      g = 0.5f;
    } else if (step < 1000) {
      g = 0.05f;
    } else if (step < 1700) {
      g = -0.45f;
    } else {
      g = 0.7f * std::sin(static_cast<float>(step - 1700) * 0.004f);
    }

    // A finger dam that comes down, is dragged along the bar, and lifts.
    bool damTouched = false;
    if (step >= 100 && step < 600 && step % 20 == 0) {
      bench.sim.setDam(70 + (step - 100) / 4, 43);
      damTouched = true;
    } else if (step >= 2200 && step < 3000 && step % 25 == 0) {
      bench.sim.setDam(260 - (step - 2200) / 5, 20 + (step - 2200) / 16);
      damTouched = true;
    }
    if (step == 600 || step == 3000) {
      bench.sim.clearDam();
    }
    if (damTouched) {
      dam.place(bench.sim);
    }

    const bool shake = step == 350 || step == 1200 || step == 2500 || step == 3800 || step == 4999;
    if (shake) {
      bench.sim.scatter();
    }

    bench.sim.step(g);
    totalImpacts += static_cast<uint32_t>(bench.sim.impactCount());
    TEST_ASSERT_LESS_OR_EQUAL_INT(kMaxImpactsPerStep, bench.sim.impactCount());
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      TEST_ASSERT_LESS_THAN_UINT16(kCols, bench.sim.impacts()[i].xCell);
    }

    dam.check(bench.sim);
    if (shake || damTouched || step % 7 == 0) {
      assertConsistent(bench.sim);
    }
  }
  assertConsistent(bench.sim);
  TEST_ASSERT_GREATER_THAN_UINT32(100, totalImpacts);
}

void test_dam_holds_sand_back() {
  // One finger is a rock in the stream, not a plug: nothing enters the disc,
  // and the sand flows around it.
  Bench bench;
  const int damX = 60;
  bench.sim.setDam(damX, 43);
  DamWatch dam;
  TEST_ASSERT_EQUAL_INT(0, dam.place(bench.sim));
  for (int step = 0; step < 1500; ++step) {
    bench.sim.step(0.5f);
    dam.check(bench.sim);
  }
  int inside = 0;
  int passed = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    const Grain &grain = bench.sim.grain(i);
    inside += bench.sim.damContains(grain.x, grain.y) ? 1 : 0;
    passed += grain.x > damX + kDamRadiusCells ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, inside, "sand got under the finger");
  TEST_ASSERT_GREATER_THAN_INT(kGrainCount / 2, passed);
  assertConsistent(bench.sim);

  // Sand in the lanes the dam blocks waits behind it, and runs on when the
  // finger lifts.
  int waiting = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    waiting += bench.sim.grain(i).x < damX ? 1 : 0;
  }
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, waiting, "nothing was held back by the dam");
  bench.sim.clearDam();
  TEST_ASSERT_FALSE(bench.sim.damActive());
  bench.run(0.5f, 1500);
  for (int i = 0; i < kGrainCount; ++i) {
    TEST_ASSERT_GREATER_OR_EQUAL_INT(kFarStartX, bench.sim.grain(i).x);
  }

  // A finger that comes down ON sand: those grains leave (all of them, not
  // only the outer ring), none may enter.
  Bench covered;
  covered.sim.setDam(20, 43);
  DamWatch under;
  const int before = under.place(covered.sim);
  TEST_ASSERT_GREATER_THAN_INT(50, before);
  int after = before;
  for (int step = 0; step < 600; ++step) {
    covered.sim.step(0.5f);
    after = under.check(covered.sim);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, after, "sand stayed frozen under the finger");
  assertConsistent(covered.sim);

  // The same on a settled pile at the far end, pouring back: the clump under
  // the finger drains with the rest. A shake cannot throw sand under it.
  Bench far;
  far.run(0.6f, 2500);
  far.run(0.0f, 100);
  far.sim.setDam(305, 43);
  DamWatch farWatch;
  TEST_ASSERT_GREATER_THAN_INT(50, farWatch.place(far.sim));
  far.sim.scatter();
  farWatch.check(far.sim);
  int left = 0;
  for (int step = 0; step < 900; ++step) {
    far.sim.step(-0.6f);
    left = farWatch.check(far.sim);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, left, "sand stayed frozen under the finger at the far end");
  assertConsistent(far.sim);
}

void test_stillness_below_the_dead_zone() {
  for (float g : {0.10f, -0.10f, 0.0f}) {
    Bench bench;
    const std::vector<uint32_t> before = bench.positions();
    int moved = 0;
    int mobile = 0;
    int impacts = 0;
    for (int step = 0; step < 2000; ++step) {
      bench.sim.step(g);
      moved += bench.sim.movedLastStep();
      mobile += bench.sim.mobileCount();
      impacts += bench.sim.impactCount();
    }
    TEST_ASSERT_EQUAL_INT(0, moved);
    TEST_ASSERT_EQUAL_INT(0, mobile);
    TEST_ASSERT_EQUAL_INT(0, impacts);
    TEST_ASSERT_TRUE(before == bench.positions());
  }
}

void test_hysteresis_ramp_ends_at_rest() {
  Bench bench;
  int peakMobile = 0;
  // 0.10 -> 0.20 -> 0.10, slowly, then hold.
  for (int step = 0; step < 400; ++step) {
    bench.sim.step(0.10f + 0.10f * static_cast<float>(step) / 400.0f);
  }
  for (int step = 0; step < 200; ++step) {
    bench.sim.step(0.20f);
    peakMobile = bench.sim.mobileCount() > peakMobile ? bench.sim.mobileCount() : peakMobile;
  }
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(100, peakMobile, "0.20 g should loosen some sand");
  for (int step = 0; step < 400; ++step) {
    bench.sim.step(0.20f - 0.10f * static_cast<float>(step) / 400.0f);
  }
  bench.run(0.10f, 100);
  const std::vector<uint32_t> settled = bench.positions();
  int moved = 0;
  for (int step = 0; step < 300; ++step) {
    bench.sim.step(0.10f);
    moved += bench.sim.movedLastStep();
    TEST_ASSERT_EQUAL_INT(0, bench.sim.mobileCount());
  }
  TEST_ASSERT_EQUAL_INT(0, moved);
  TEST_ASSERT_TRUE(settled == bench.positions());
}

void test_hysteresis_band_keeps_loose_grains_loose() {
  // Loosened at 0.30 g, a grain stays loose down to kRestHysteresisG below its
  // own threshold: backing off 0.02 g releases none, backing off 0.06 g some.
  Bench bench;
  bench.run(0.30f, 100);
  const int at30 = bench.sim.mobileCount();
  bench.run(0.28f, 100);
  const int at28 = bench.sim.mobileCount();
  bench.run(0.24f, 100);
  const int at24 = bench.sim.mobileCount();
  TEST_ASSERT_GREATER_THAN_INT(0, at30);
  TEST_ASSERT_EQUAL_INT(at30, at28);
  TEST_ASSERT_LESS_THAN_INT(at30, at24);

  // Coming up from rest to 0.28 g loosens fewer than coming down to it.
  Bench rising;
  rising.run(0.28f, 100);
  TEST_ASSERT_LESS_THAN_INT(at28, rising.sim.mobileCount());
}

void pourUntilSettled(Bench &bench, float g, int *stepsOut) {
  uint32_t previous = bench.sumX();
  int settledAt = -1;
  for (int step = 1; step <= 4000; ++step) {
    bench.sim.step(g);
    const uint32_t sum = bench.sumX();
    if (g > 0.0f) {
      TEST_ASSERT_GREATER_OR_EQUAL_UINT32_MESSAGE(previous, sum, "mean x went down while pouring toward +x");
    } else {
      TEST_ASSERT_LESS_OR_EQUAL_UINT32_MESSAGE(previous, sum, "mean x went up while pouring toward -x");
    }
    previous = sum;

    bool allThere = true;
    for (int i = 0; i < kGrainCount && allThere; ++i) {
      const int x = bench.sim.grain(i).x;
      allThere = g > 0.0f ? x >= kFarStartX : x < kNearEndX;
    }
    if (allThere) {
      settledAt = step;
      break;
    }
  }
  *stepsOut = settledAt;
}

void test_downhill_both_ways() {
  Bench bench;
  const uint32_t startSum = bench.sumX();
  int steps = 0;
  pourUntilSettled(bench, 0.5f, &steps);
  char message[96];
  std::snprintf(message, sizeof(message), "+0.5 g: all grains in the far 15%% after %d steps (%.1f s)", steps,
                static_cast<double>(steps) / kSimHz);
  TEST_MESSAGE(message);
  TEST_ASSERT_TRUE_MESSAGE(steps > 0, "not every grain reached the far 15 % within 4000 steps");
  TEST_ASSERT_GREATER_THAN_UINT32(startSum, bench.sumX());
  assertConsistent(bench.sim);

  // Level for a moment (the tilt filter still remembers +0.5 g), then back:
  // the mirror image.
  bench.run(0.0f, 60);
  TEST_ASSERT_EQUAL_INT(0, bench.sim.mobileCount());
  pourUntilSettled(bench, -0.5f, &steps);
  std::snprintf(message, sizeof(message), "-0.5 g: all grains in the near 15%% after %d steps (%.1f s)", steps,
                static_cast<double>(steps) / kSimHz);
  TEST_MESSAGE(message);
  TEST_ASSERT_TRUE_MESSAGE(steps > 0, "not every grain came back to the near 15 % within 4000 steps");
  assertConsistent(bench.sim);
}

void test_intensity_follows_tilt() {
  Bench slight;
  Bench steep;
  uint32_t slightImpacts = 0;
  uint32_t steepImpacts = 0;
  uint32_t slightMoves = 0;
  uint32_t steepMoves = 0;
  int slightMobile = 0;
  int steepMobile = 0;
  for (int step = 0; step < 900; ++step) {
    slight.sim.step(0.18f);
    steep.sim.step(0.45f);
    if (step == 60) {
      slightMobile = slight.sim.mobileCount();
      steepMobile = steep.sim.mobileCount();
    }
    slightImpacts += static_cast<uint32_t>(slight.sim.impactCount()) + slight.sim.impactOverflow();
    steepImpacts += static_cast<uint32_t>(steep.sim.impactCount()) + steep.sim.impactOverflow();
    slightMoves += static_cast<uint32_t>(slight.sim.movedLastStep());
    steepMoves += static_cast<uint32_t>(steep.sim.movedLastStep());
  }
  char message[128];
  std::snprintf(message, sizeof(message), "mobile %d vs %d, impacts in 10 s %u vs %u, moves %u vs %u", slightMobile,
                steepMobile, static_cast<unsigned>(slightImpacts), static_cast<unsigned>(steepImpacts),
                static_cast<unsigned>(slightMoves), static_cast<unsigned>(steepMoves));
  TEST_MESSAGE(message);

  TEST_ASSERT_EQUAL_INT_MESSAGE(kGrainCount, steepMobile, "0.45 g should loosen every grain");
  TEST_ASSERT_GREATER_THAN_INT(0, slightMobile);
  TEST_ASSERT_LESS_THAN_INT_MESSAGE(steepMobile / 4, slightMobile, "0.18 g should loosen under 25 % of 0.45 g");
  // Slight tilt = a few separate notes; steep tilt = a downpour.
  TEST_ASSERT_GREATER_THAN_UINT32(0, slightImpacts);
  TEST_ASSERT_LESS_THAN_UINT32(steepImpacts / 4, slightImpacts);
  TEST_ASSERT_LESS_THAN_UINT32(steepMoves, slightMoves);
}

void test_impacts_are_peg_and_pile_hits() {
  Bench bench;
  uint32_t pegHits = 0;
  uint32_t pileHits = 0;
  uint32_t overflow = 0;
  for (int step = 0; step < 1500; ++step) {
    bench.sim.step(0.5f);
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      const Impact &impact = bench.sim.impacts()[i];
      TEST_ASSERT_GREATER_OR_EQUAL_UINT8(kImpactEnergyBase + kMinRunCells * kImpactEnergyPerRunCell, impact.energy);
      if (impact.kind == ImpactKind::Peg) {
        ++pegHits;
        // A peg hit is reported from the cell in front of the peg.
        TEST_ASSERT_EQUAL_INT(kPegSpacingX - 1, impact.xCell % kPegSpacingX);
      } else {
        ++pileHits;
      }
    }
    overflow += bench.sim.impactOverflow();
  }
  char message[96];
  std::snprintf(message, sizeof(message), "one pour: %u peg hits, %u landings, %u over the cap",
                static_cast<unsigned>(pegHits), static_cast<unsigned>(pileHits), static_cast<unsigned>(overflow));
  TEST_MESSAGE(message);
  TEST_ASSERT_GREATER_THAN_UINT32(500, pegHits);
  TEST_ASSERT_GREATER_THAN_UINT32(50, pileHits);
}

void test_peg_hits_spread_along_the_bar() {
  // The glissando depends on sand striking pegs all the way down the tube,
  // not only where the pile starts.
  Bench bench;
  uint32_t perEighth[8] = {};
  for (int step = 0; step < 1500; ++step) {
    bench.sim.step(0.5f);
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      if (bench.sim.impacts()[i].kind == ImpactKind::Peg) {
        ++perEighth[bench.sim.impacts()[i].xCell * 8 / kCols];
      }
    }
  }
  char message[128];
  std::snprintf(message, sizeof(message), "peg hits per eighth of the bar: %u %u %u %u %u %u %u %u",
                static_cast<unsigned>(perEighth[0]), static_cast<unsigned>(perEighth[1]),
                static_cast<unsigned>(perEighth[2]), static_cast<unsigned>(perEighth[3]),
                static_cast<unsigned>(perEighth[4]), static_cast<unsigned>(perEighth[5]),
                static_cast<unsigned>(perEighth[6]), static_cast<unsigned>(perEighth[7]));
  TEST_MESSAGE(message);
  for (int i = 0; i < 8; ++i) {
    TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(20, perEighth[i], "a stretch of the bar is silent");
  }
}

struct PegTally {
  uint32_t total = 0;
  uint32_t perQuarter[4] = {};  // quarters of the bar in pour order
  uint32_t lateHalf = 0;        // hits in the second half of the run
};

// Peg hits (including those over the per-step cap in the total) while the
// sand is held at one tilt.
PegTally pourAndCount(Bench &bench, float g, int steps) {
  PegTally tally;
  for (int step = 0; step < steps; ++step) {
    bench.sim.step(g);
    uint32_t hits = bench.sim.impactOverflow();
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      const Impact &impact = bench.sim.impacts()[i];
      if (impact.kind != ImpactKind::Peg) {
        continue;
      }
      ++hits;
      const int along = g > 0.0f ? impact.xCell : kCols - 1 - impact.xCell;
      ++tally.perQuarter[along * 4 / kCols];
    }
    tally.total += hits;
    if (step >= steps / 2) {
      tally.lateHalf += hits;
    }
  }
  return tally;
}

void test_slight_tilt_keeps_playing_along_the_bar() {
  // Slight tilt = a few separate notes that run the length of the bar and do
  // not dry up: a lone grain keeps meeting pegs (lane drift) and the pile
  // keeps giving grains up (face erosion). 40 s at each tilt, from the
  // initial packing and from a settled pile poured the other way.
  const int steps = 40 * kSimHz;
  for (float g : {0.18f, 0.20f, 0.22f}) {
    for (bool settledFirst : {false, true}) {
      Bench bench;
      if (settledFirst) {
        bench.run(0.6f, 2500);
        bench.run(0.0f, 100);
      }
      const PegTally tally = pourAndCount(bench, settledFirst ? -g : g, steps);
      char message[160];
      std::snprintf(message, sizeof(message), "%.2f g %s: %u peg hits in 40 s, per quarter %u %u %u %u, second half %u",
                    static_cast<double>(g), settledFirst ? "pouring back" : "first pour",
                    static_cast<unsigned>(tally.total), static_cast<unsigned>(tally.perQuarter[0]),
                    static_cast<unsigned>(tally.perQuarter[1]), static_cast<unsigned>(tally.perQuarter[2]),
                    static_cast<unsigned>(tally.perQuarter[3]), static_cast<unsigned>(tally.lateHalf));
      TEST_MESSAGE(message);
      for (uint32_t quarter : tally.perQuarter) {
        TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(20, quarter, "a quarter of the bar is silent at slight tilt");
      }
      TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(40, tally.lateHalf, "the trickle dried up while the bar was held");
      assertConsistent(bench.sim);
    }
  }
  // Separate notes, not a hiss: well under one peg hit per step at 0.18 g.
  Bench slight;
  TEST_ASSERT_LESS_THAN_UINT32(static_cast<uint32_t>(steps) / 2, pourAndCount(slight, 0.18f, steps).total);
}

void test_pour_ramps_with_tilt() {
  // No cliff between a trickle and a downpour: over 20 s the peg-hit count
  // grows with every 0.03 g of tilt and never by more than kMaxRampRatio.
  constexpr uint32_t kMaxRampRatio = 10;
  const float tilts[] = {0.15f, 0.18f, 0.21f, 0.24f, 0.27f, 0.30f};
  uint32_t previous = 0;
  char message[160];
  size_t used = 0;
  for (float g : tilts) {
    Bench bench;
    const uint32_t hits = pourAndCount(bench, g, 20 * kSimHz).total;
    used += static_cast<size_t>(std::snprintf(message + used, sizeof(message) - used, " %.2f g: %u", static_cast<double>(g),
                                              static_cast<unsigned>(hits)));
    TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(previous, hits, "more tilt did not give more peg hits");
    if (previous > 0) {
      TEST_ASSERT_LESS_THAN_UINT32_MESSAGE(previous * kMaxRampRatio, hits, "the pour jumps instead of ramping");
    }
    previous = hits;
  }
  TEST_MESSAGE(message);
}

void test_scatter_moves_sand_and_keeps_it_legal() {
  // The sand is nearly always a packed pile at one end, so a shake has to
  // throw grains out of the pile, not only loosen its face.
  for (bool settledFirst : {false, true}) {
    Bench bench;
    if (settledFirst) {
      bench.run(0.6f, 2500);
      bench.run(0.0f, 100);
    }
    const std::vector<uint32_t> before = bench.positions();
    const int displaced = bench.sim.scatter();
    char message[96];
    std::snprintf(message, sizeof(message), "one shake of a %s pile moves %d of %d grains",
                  settledFirst ? "settled" : "freshly packed", displaced, kGrainCount);
    TEST_MESSAGE(message);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(kGrainCount / 4, displaced, "a shake barely moves a packed pile");
    assertConsistent(bench.sim);
    const std::vector<uint32_t> after = bench.positions();
    int changed = 0;
    int farThrows = 0;
    for (int i = 0; i < kGrainCount; ++i) {
      if (before[i] == after[i]) {
        continue;
      }
      ++changed;
      const int dx = static_cast<int>(after[i] / kRows) - static_cast<int>(before[i] / kRows);
      const int dy = static_cast<int>(after[i] % kRows) - static_cast<int>(before[i] % kRows);
      TEST_ASSERT_LESS_OR_EQUAL_INT(kScatterCells, std::abs(dx));
      TEST_ASSERT_LESS_OR_EQUAL_INT(kScatterCells, std::abs(dy));
      // A throw is a straight line along one of the eight directions.
      TEST_ASSERT_TRUE(dx == 0 || dy == 0 || std::abs(dx) == std::abs(dy));
      farThrows += std::abs(dx) > kScatterCells / 3 || std::abs(dy) > kScatterCells / 3 ? 1 : 0;
    }
    TEST_ASSERT_EQUAL_INT(displaced, changed);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(kGrainCount / 20, farThrows, "no grain was thrown far");
    // A shake moves sand; it does not make it roll.
    bench.run(0.0f, 5);
    TEST_ASSERT_EQUAL_INT(0, bench.sim.movedLastStep());
  }

  // Loose sand in the open scatters widely.
  Bench loose;
  loose.run(0.5f, 150);
  TEST_ASSERT_GREATER_THAN_INT(kGrainCount / 2, loose.sim.scatter());
  assertConsistent(loose.sim);
}

void test_determinism() {
  Bench a(1234);
  Bench b(1234);
  Bench c(99);
  TEST_ASSERT_EQUAL_UINT32(a.sim.checksum(), b.sim.checksum());
  for (int step = 0; step < 1200; ++step) {
    const float g = 0.6f * std::sin(static_cast<float>(step) * 0.01f);
    if (step == 400) {
      a.sim.scatter();
      b.sim.scatter();
      c.sim.scatter();
    }
    if (step == 500) {
      a.sim.setDam(150, 40);
      b.sim.setDam(150, 40);
      c.sim.setDam(150, 40);
    }
    a.sim.step(g);
    b.sim.step(g);
    c.sim.step(g);
    TEST_ASSERT_EQUAL_INT(a.sim.impactCount(), b.sim.impactCount());
  }
  TEST_ASSERT_EQUAL_UINT32(a.sim.checksum(), b.sim.checksum());
  TEST_ASSERT_NOT_EQUAL(a.sim.checksum(), c.sim.checksum());
}

void test_detached_sim_is_inert() {
  SandSim sim;
  TEST_ASSERT_FALSE(sim.attached());
  sim.reset(1);
  sim.step(0.5f);
  TEST_ASSERT_EQUAL_INT(0, sim.scatter());
  TEST_ASSERT_EQUAL_INT(0, sim.movedLastStep());
  TEST_ASSERT_EQUAL_UINT32(0, sim.checksum());

  uint16_t pixels[8];
  SandPalette palette;
  palette.background = 0x1234;
  rasterColumn(sim, palette, 10, 0, 8, pixels);
  for (uint16_t pixel : pixels) {
    TEST_ASSERT_EQUAL_HEX16(0x1234, pixel);
  }

  // A half-lent pair of buffers is refused rather than dereferenced.
  std::vector<uint8_t> grid(SandSim::kGridBytes);
  sim.attach(grid.data(), nullptr);
  TEST_ASSERT_FALSE(sim.attached());
  sim.step(0.5f);

  // A bad sample (NaN) is treated as level and cannot poison the filter.
  Bench bench;
  bench.sim.step(std::nanf(""));
  bench.run(0.0f, 10);
  TEST_ASSERT_EQUAL_INT(0, bench.sim.mobileCount());
  TEST_ASSERT_TRUE(bench.sim.gravity() == 0.0f);
}

void test_step_clock() {
  StepClock clock;
  // 33 ms frames for 10 s: 90 steps per second on average, never a burst.
  int total = 0;
  for (int frame = 0; frame < 303; ++frame) {
    const int steps = clock.advance(33);
    TEST_ASSERT_TRUE(steps == 2 || steps == 3);
    total += steps;
  }
  TEST_ASSERT_INT_WITHIN(1, 303 * 33 * kSimHz / 1000, total);
  TEST_ASSERT_EQUAL_UINT32(0, clock.droppedSteps());

  // Fast loop passes owe nothing until a step's worth of time has passed.
  clock.reset();
  int quick = 0;
  for (int pass = 0; pass < 100; ++pass) {
    quick += clock.advance(1);
  }
  TEST_ASSERT_EQUAL_INT(9, quick);

  // A stall is capped and the excess dropped, not carried over.
  clock.reset();
  TEST_ASSERT_EQUAL_INT(kMaxStepsPerFrame, clock.advance(400));
  TEST_ASSERT_GREATER_THAN_UINT32(0, clock.droppedSteps());
  TEST_ASSERT_EQUAL_INT(0, clock.advance(5));
  TEST_ASSERT_EQUAL_INT(kMaxStepsPerFrame, clock.advance(0xFFFFFFFFu));
}

void test_raster_column() {
  Bench bench;
  const SandPalette palette = testPalette();
  uint16_t column[kScreenHeightPx];

  // Column 0 holds resting grains from wall to wall.
  rasterColumn(bench.sim, palette, 0, 0, kScreenHeightPx, column);
  TEST_ASSERT_EQUAL_HEX16(palette.wall, column[0]);
  TEST_ASSERT_EQUAL_HEX16(palette.wall, column[1]);
  TEST_ASSERT_EQUAL_HEX16(palette.wall, column[kScreenHeightPx - 1]);
  for (int y = kCellPx; y < kScreenHeightPx - kCellPx; ++y) {
    const uint8_t cell = bench.sim.cell(0, y / kCellPx);
    TEST_ASSERT_EQUAL_HEX16(palette.grainRest[(cell & kCellTypeMask) - kCellGrainFirst], column[y]);
  }

  // Both pixel columns of a cell are the same; an empty stretch with a peg.
  const int pegPx = 160 * kCellPx;  // x = 160 is an even peg column: pegs from kPegFirstRow
  uint16_t twin[kScreenHeightPx];
  rasterColumn(bench.sim, palette, pegPx, 0, kScreenHeightPx, column);
  rasterColumn(bench.sim, palette, pegPx + 1, 0, kScreenHeightPx, twin);
  TEST_ASSERT_EQUAL_MEMORY(column, twin, sizeof(column));
  TEST_ASSERT_TRUE(SandSim::pegAt(160, kPegFirstRow));
  TEST_ASSERT_EQUAL_HEX16(palette.peg, column[kPegFirstRow * kCellPx]);
  TEST_ASSERT_EQUAL_HEX16(palette.peg, column[kPegFirstRow * kCellPx + 1]);
  TEST_ASSERT_EQUAL_HEX16(palette.wall, column[0]);
  TEST_ASSERT_EQUAL_HEX16(palette.background, column[kPegFirstRow * kCellPx + 2]);

  // A partial band (the ColumnFn contract allows any yStart / count).
  uint16_t band[10];
  rasterColumn(bench.sim, palette, pegPx, 3, 10, band);
  TEST_ASSERT_EQUAL_MEMORY(column + 3, band, sizeof(band));

  // The dam shows on empty cells as a disc; pegs stay visible through it.
  bench.sim.setDam(164, 40);
  rasterColumn(bench.sim, palette, 164 * kCellPx, 0, kScreenHeightPx, column);
  TEST_ASSERT_EQUAL_HEX16(palette.dam, column[40 * kCellPx]);
  TEST_ASSERT_EQUAL_HEX16(palette.dam, column[(40 - kDamRadiusCells) * kCellPx]);
  TEST_ASSERT_EQUAL_HEX16(palette.background, column[(40 - kDamRadiusCells - 1) * kCellPx]);
  rasterColumn(bench.sim, palette, (164 + kDamRadiusCells + 1) * kCellPx, 0, kScreenHeightPx, column);
  TEST_ASSERT_EQUAL_HEX16(palette.background, column[40 * kCellPx]);
  bench.sim.clearDam();

  // A struck peg glows in three tiers as it fades, and at the top two tiers
  // lights its four empty neighbours one tier dimmer: a 6 x 6 px plus.
  bench.sim.glowNearest(160, kPegFirstRow);
  TEST_ASSERT_EQUAL_UINT8(255, bench.sim.pegGlow(160, kPegFirstRow));
  const auto pixel = [&](int cellX, int cellY) {
    uint16_t one[1];
    rasterColumn(bench.sim, palette, cellX * kCellPx, cellY * kCellPx, 1, one);
    return one[0];
  };
  const int expectBloom[3] = {1, 2, -1};
  const uint8_t fade[3] = {86, 85, 84};  // 255 -> 169 -> 84 -> 0: one step per tier
  for (int tier = 0; tier < kGlowTiers; ++tier) {
    TEST_ASSERT_EQUAL_HEX16(palette.pegGlow[tier], pixel(160, kPegFirstRow));
    const uint16_t bloom = expectBloom[tier] < 0 ? palette.background : palette.pegGlow[expectBloom[tier]];
    TEST_ASSERT_EQUAL_HEX16(bloom, pixel(159, kPegFirstRow));
    TEST_ASSERT_EQUAL_HEX16(bloom, pixel(161, kPegFirstRow));
    TEST_ASSERT_EQUAL_HEX16(bloom, pixel(160, kPegFirstRow - 1));
    TEST_ASSERT_EQUAL_HEX16(bloom, pixel(160, kPegFirstRow + 1));
    TEST_ASSERT_EQUAL_HEX16(palette.background, pixel(161, kPegFirstRow + 1));  // a plus, not a square
    bench.sim.decayGlow(fade[tier]);
  }
  TEST_ASSERT_FALSE(bench.sim.glowing());
  TEST_ASSERT_EQUAL_HEX16(palette.peg, pixel(160, kPegFirstRow));
  TEST_ASSERT_EQUAL_HEX16(palette.background, pixel(159, kPegFirstRow));

  // Moving grains are full ink, resting ones a shade.
  bench.run(0.5f, 40);
  int movingSeen = 0;
  for (int i = 0; i < kGrainCount; ++i) {
    const Grain &grain = bench.sim.grain(i);
    const uint8_t cell = bench.sim.cell(grain.x, grain.y);
    const uint16_t expect = (cell & kCellMovingBit) != 0 ? palette.grainMoving
                                                          : palette.grainRest[(cell & kCellTypeMask) - kCellGrainFirst];
    movingSeen += (cell & kCellMovingBit) != 0 ? 1 : 0;
    TEST_ASSERT_EQUAL_HEX16(expect, pixel(grain.x, grain.y));
  }
  TEST_ASSERT_GREATER_THAN_INT(100, movingSeen);
  bench.sim.decayGlow(255);

  // Out of range input is background, never a wild read.
  rasterColumn(bench.sim, palette, kScreenWidthPx, 0, 4, column);
  TEST_ASSERT_EQUAL_HEX16(palette.background, column[0]);
  rasterColumn(bench.sim, palette, 0, kScreenHeightPx - 1, 3, column);
  TEST_ASSERT_EQUAL_HEX16(palette.wall, column[0]);
  TEST_ASSERT_EQUAL_HEX16(palette.background, column[1]);
}

void test_glow_slots_are_unique() {
  std::vector<int> owner(kPegSlots, -1);
  int pegs = 0;
  for (int x = 0; x < kCols; ++x) {
    for (int y = 0; y < kRows; ++y) {
      if (!SandSim::pegAt(x, y)) {
        continue;
      }
      ++pegs;
      const int slot = SandSim::glowSlot(x, y);
      TEST_ASSERT_TRUE(slot >= 0 && slot < kPegSlots);
      TEST_ASSERT_EQUAL_INT_MESSAGE(-1, owner[slot], "two pegs share a glow slot");
      owner[slot] = x * kRows + y;
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(400, pegs);
}

void test_peg_impacts_light_their_peg() {
  // Clear all glow, step, and compare: with no impact over the cap, every Peg
  // impact lit the peg in front of it and nothing else is lit; a step with
  // only Pile impacts lights nothing.
  Bench bench;
  int checkedSteps = 0;
  int pileOnlySteps = 0;
  for (int step = 0; step < 1500; ++step) {
    bench.sim.decayGlow(255);
    TEST_ASSERT_FALSE(bench.sim.glowing());
    bench.sim.step(0.5f);
    if (bench.sim.impactOverflow() != 0) {
      continue;
    }
    std::vector<uint8_t> struckColumn(kCols, 0);
    int pegImpacts = 0;
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      const Impact &impact = bench.sim.impacts()[i];
      if (impact.kind == ImpactKind::Peg) {
        ++pegImpacts;
        struckColumn[impact.xCell + 1] = 1;  // pouring toward +x
      }
    }
    int lit = 0;
    for (int x = 0; x < kCols; ++x) {
      int litHere = 0;
      for (int y = 0; y < kRows; ++y) {
        if (bench.sim.pegGlow(x, y) != 0) {
          TEST_ASSERT_EQUAL_UINT8(255, bench.sim.pegGlow(x, y));
          ++litHere;
        }
      }
      TEST_ASSERT_TRUE_MESSAGE(litHere == 0 || struckColumn[x] != 0, "a peg lit without a Peg impact");
      TEST_ASSERT_TRUE_MESSAGE(struckColumn[x] == 0 || litHere > 0, "a Peg impact left its peg dark");
      lit += litHere;
    }
    TEST_ASSERT_LESS_OR_EQUAL_INT(pegImpacts, lit);
    if (pegImpacts == 0 && bench.sim.impactCount() > 0) {
      ++pileOnlySteps;
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, lit, "a Pile impact lit a peg");
    }
    ++checkedSteps;
  }
  TEST_ASSERT_GREATER_THAN_INT(500, checkedSteps);
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, pileOnlySteps, "no step with only Pile impacts to check");

  // A lit peg fades back to 0 and reports when it is done.
  Bench tap;
  tap.sim.glowNearest(101, 41);  // nearest peg: (104, 42)
  TEST_ASSERT_EQUAL_UINT8(255, tap.sim.pegGlow(104, 42));
  TEST_ASSERT_EQUAL_UINT8(0, tap.sim.pegGlow(96, 39));
  TEST_ASSERT_EQUAL_UINT8(0, tap.sim.pegGlow(101, 41));  // not a peg
  TEST_ASSERT_TRUE(tap.sim.decayGlow(85));
  TEST_ASSERT_EQUAL_UINT8(170, tap.sim.pegGlow(104, 42));
  TEST_ASSERT_TRUE(tap.sim.decayGlow(85));
  TEST_ASSERT_FALSE(tap.sim.decayGlow(100));
  TEST_ASSERT_EQUAL_UINT8(0, tap.sim.pegGlow(104, 42));
  TEST_ASSERT_FALSE(tap.sim.glowing());
  // reset() clears the glow.
  tap.sim.glowNearest(0, 0);
  TEST_ASSERT_TRUE(tap.sim.glowing());
  tap.sim.reset(kSeed);
  TEST_ASSERT_FALSE(tap.sim.glowing());
}

void test_layout_without_neck_is_unchanged() {
  // neck = false (the default) is the layout every earlier build packed: the
  // same checksum as before the timer existed, pegs in column kNeckCol.
  Bench plain;
  Bench explicitOff(kSeed, false);
  TEST_ASSERT_FALSE(plain.sim.neckActive());
  TEST_ASSERT_EQUAL_UINT32(0x5E22325Eu, plain.sim.checksum());
  TEST_ASSERT_EQUAL_UINT32(plain.sim.checksum(), explicitOff.sim.checksum());
  for (int y = 1; y < kRows - 1; ++y) {
    TEST_ASSERT_EQUAL_UINT8(SandSim::pegAt(kNeckCol, y) ? kCellSolid : kCellEmpty, plain.sim.cell(kNeckCol, y));
  }
  TEST_ASSERT_FALSE(plain.sim.meterNeck(1));

  // With the neck: a solid column, and the same packing, all left of it.
  Bench neck(kSeed, true);
  TEST_ASSERT_TRUE(neck.sim.neckActive());
  assertConsistent(neck.sim);
  TEST_ASSERT_EQUAL_INT(kGrainCount, neck.sim.countBelowX(kNeckCol));
  TEST_ASSERT_EQUAL_INT(0, neck.sim.countBelowX(0));
  for (int i = 0; i < kGrainCount; ++i) {
    TEST_ASSERT_EQUAL_UINT32(plain.positions()[i], neck.positions()[i]);
  }
  // The neck is a wall, not pegs: a tap there lights a real peg beside it.
  neck.sim.glowNearest(kNeckCol, kPegFirstRow);
  TEST_ASSERT_EQUAL_UINT8(0, neck.sim.pegGlow(kNeckCol, kPegFirstRow));
  TEST_ASSERT_TRUE(neck.sim.glowing());
}

void test_neck_conservation_and_exclusion() {
  // A scripted trace with the neck in: pours both ways, metering both ways,
  // shakes and a dam. No grain is lost, none ever sits in the neck, and no
  // grain strikes the neck as if it were a peg.
  Bench bench(kSeed, true);
  DamWatch dam;
  int metered = 0;
  for (int step = 0; step < 4000; ++step) {
    const float g = step < 1500 ? 0.8f : (step < 2500 ? -0.6f : 0.7f * std::sin(static_cast<float>(step) * 0.01f));
    if (step == 300 || step == 2000 || step == 3300) {
      bench.sim.scatter();
    }
    if (step == 1000) {
      bench.sim.setDam(kNeckCol + 12, kNeckRow);
      dam.place(bench.sim);
    } else if (step == 1400) {
      bench.sim.clearDam();
    }
    bench.sim.step(g);
    const int dir = bench.sim.gravity() >= 0.0f ? 1 : -1;
    for (int i = 0; i < 2; ++i) {
      metered += bench.sim.meterNeck(step % 3 == 0 ? -dir : dir) ? 1 : 0;
    }
    for (int i = 0; i < bench.sim.impactCount(); ++i) {
      const Impact &impact = bench.sim.impacts()[i];
      if (impact.kind == ImpactKind::Peg) {
        TEST_ASSERT_NOT_EQUAL_MESSAGE(kNeckCol, impact.xCell, "a Peg impact at the neck");
        TEST_ASSERT_NOT_EQUAL_MESSAGE(kNeckCol, impact.xCell + dir, "the neck struck as a peg");
      }
    }
    dam.check(bench.sim);
    if (step % 50 == 0) {
      assertConsistent(bench.sim);
    }
    for (int y = 0; y < kRows; ++y) {
      TEST_ASSERT_EQUAL_UINT8(kCellSolid, bench.sim.cell(kNeckCol, y));
    }
  }
  assertConsistent(bench.sim);
  TEST_ASSERT_GREATER_THAN_INT(500, metered);
}

struct DrainResult {
  int doneCount = 0;
  float doneAtS = -1.0f;  // seconds since the run started, at the first done
};

// The firmware loop on the host: one sim step per 1/kSimHz s, then the timer
// and whatever it meters.
DrainResult drain(Bench &bench, SandTimer &timer, float g, uint64_t &stepIndex, int steps) {
  DrainResult result;
  const uint64_t first = stepIndex;
  for (int i = 0; i < steps; ++i, ++stepIndex) {
    bench.sim.step(g);
    const uint32_t nowMs = static_cast<uint32_t>(stepIndex * 1000u / kSimHz);
    const SandTimer::Step step = timer.update(bench.sim.gravity(), bench.sim.countBelowX(kNeckCol), nowMs);
    for (int m = 0; m < step.meters; ++m) {
      bench.sim.meterNeck(step.meterDir);
    }
    if (step.done) {
      if (result.doneCount++ == 0) {
        result.doneAtS = static_cast<float>(stepIndex - first) / kSimHz;
      }
    }
  }
  return result;
}

void test_timer_drains_through_the_neck() {
  // A 60 s timer stood on end at 1 g empties the top side within 63 s, fires
  // done once, and turned over runs again the other way.
  Bench bench(kSeed, true);
  SandTimer timer;
  timer.configure(60000);
  uint64_t stepIndex = 0;
  const int steps = 63 * kSimHz;

  const DrainResult down = drain(bench, timer, 1.0f, stepIndex, steps);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, bench.sim.countBelowX(kNeckCol), "sand left above the neck");
  TEST_ASSERT_EQUAL_INT(1, down.doneCount);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Done);
  assertConsistent(bench.sim);

  const DrainResult back = drain(bench, timer, -1.0f, stepIndex, steps);
  TEST_ASSERT_EQUAL_INT_MESSAGE(kGrainCount, bench.sim.countBelowX(kNeckCol), "turned over, the left side did not refill");
  TEST_ASSERT_EQUAL_INT(1, back.doneCount);
  assertConsistent(bench.sim);

  char message[96];
  std::snprintf(message, sizeof(message), "timer drain seconds: %.1f down, %.1f back (60 s timer)",
                static_cast<double>(down.doneAtS), static_cast<double>(back.doneAtS));
  TEST_MESSAGE(message);
  TEST_ASSERT_TRUE(down.doneAtS > 55.0f && down.doneAtS <= 63.0f);
  TEST_ASSERT_TRUE(back.doneAtS > 55.0f && back.doneAtS <= 63.0f);
}

}  // namespace

void runSandTests() {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_layout_matches_spec);
  RUN_TEST(test_conservation_and_exclusion_over_scripted_trace);
  RUN_TEST(test_dam_holds_sand_back);
  RUN_TEST(test_stillness_below_the_dead_zone);
  RUN_TEST(test_hysteresis_ramp_ends_at_rest);
  RUN_TEST(test_hysteresis_band_keeps_loose_grains_loose);
  RUN_TEST(test_downhill_both_ways);
  RUN_TEST(test_intensity_follows_tilt);
  RUN_TEST(test_impacts_are_peg_and_pile_hits);
  RUN_TEST(test_peg_hits_spread_along_the_bar);
  RUN_TEST(test_slight_tilt_keeps_playing_along_the_bar);
  RUN_TEST(test_pour_ramps_with_tilt);
  RUN_TEST(test_scatter_moves_sand_and_keeps_it_legal);
  RUN_TEST(test_determinism);
  RUN_TEST(test_detached_sim_is_inert);
  RUN_TEST(test_step_clock);
  RUN_TEST(test_raster_column);
  RUN_TEST(test_glow_slots_are_unique);
  RUN_TEST(test_peg_impacts_light_their_peg);
  RUN_TEST(test_layout_without_neck_is_unchanged);
  RUN_TEST(test_neck_conservation_and_exclusion);
  RUN_TEST(test_timer_drains_through_the_neck);
}

}  // namespace rainstick_test
