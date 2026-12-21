#pragma once

#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "lab/rainstick/core/RainSynth.h"
#include "lab/rainstick/core/SandRaster.h"
#include "lab/rainstick/core/SandSim.h"
#include "lab/rainstick/core/SandTimer.h"

// Shared by the Rainstick host tests (test_sand.cpp, test_synth.cpp,
// test_artifacts.cpp): a simulation with its own buffers, the structural
// checks, and level / pitch measurement for the synthesiser.
namespace rainstick_test {

using namespace lab::rainstick;

constexpr uint32_t kSeed = 0xC0FFEEu;
constexpr int kFarStartX = kCols - (kCols * 15) / 100;  // 272: the far 15 % starts here
constexpr int kNearEndX = (kCols * 15) / 100;           // 48: the near 15 % ends before this

// A simulation with its own buffers (the firmware lends heap blocks instead).
struct Bench {
  std::vector<uint8_t> grid;
  std::vector<Grain> grains;
  SandSim sim;

  explicit Bench(uint32_t seed = kSeed, bool neck = false) : grid(SandSim::kGridBytes), grains(kGrainCount) {
    sim.attach(grid.data(), grains.data());
    sim.reset(seed, neck);
  }

  void run(float g, int steps) {
    for (int i = 0; i < steps; ++i) {
      sim.step(g);
    }
  }

  uint32_t sumX() const {
    uint32_t sum = 0;
    for (int i = 0; i < kGrainCount; ++i) {
      sum += sim.grain(i).x;
    }
    return sum;
  }

  std::vector<uint32_t> positions() const {
    std::vector<uint32_t> out(kGrainCount);
    for (int i = 0; i < kGrainCount; ++i) {
      out[i] = static_cast<uint32_t>(sim.grain(i).x) * kRows + sim.grain(i).y;
    }
    return out;
  }
};

inline bool isGrainCell(uint8_t cell) {
  const uint8_t type = cell & kCellTypeMask;
  return type >= kCellGrainFirst && type < kCellGrainFirst + kGrainShades;
}

// Every structural rule at once: walls, pegs and the neck intact, exactly
// kGrainCount grain cells, one grain per cell, no grain in a wall, peg or neck.
inline void assertConsistent(const SandSim &sim) {
  int grainCells = 0;
  for (int x = 0; x < kCols; ++x) {
    for (int y = 0; y < kRows; ++y) {
      const uint8_t cell = sim.cell(x, y);
      const bool solid = y == 0 || y == kRows - 1 || SandSim::pegAt(x, y) || (sim.neckActive() && x == kNeckCol);
      if (solid) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(kCellSolid, cell, "wall or peg overwritten");
      } else if (isGrainCell(cell)) {
        ++grainCells;
      } else {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(kCellEmpty, cell & kCellTypeMask, "unknown cell type");
      }
    }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(kGrainCount, grainCells, "grain cells in the grid");

  std::vector<uint8_t> taken(SandSim::kGridBytes, 0);
  for (int i = 0; i < kGrainCount; ++i) {
    const Grain &grain = sim.grain(i);
    TEST_ASSERT_TRUE_MESSAGE(grain.x < kCols && grain.y >= 1 && grain.y <= kRows - 2, "grain outside the tube");
    TEST_ASSERT_FALSE_MESSAGE(SandSim::pegAt(grain.x, grain.y), "grain inside a peg");
    TEST_ASSERT_FALSE_MESSAGE(sim.neckActive() && grain.x == kNeckCol, "grain inside the neck");
    TEST_ASSERT_TRUE_MESSAGE(isGrainCell(sim.cell(grain.x, grain.y)), "grain not on a grain cell");
    uint8_t &slot = taken[static_cast<size_t>(grain.x) * kRows + grain.y];
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, slot, "two grains share a cell");
    slot = 1;
  }
}

// "No grain in a dam cell": nothing may ENTER the dam. A grain that was under
// the finger when it came down may stay, move inside the disc and leave, so
// every grain found inside must have been inside at the previous check too.
// Call place() whenever the dam is set or moved, check() after every step.
struct DamWatch {
  std::vector<uint8_t> inside = std::vector<uint8_t>(kGrainCount, 0);

  int place(const SandSim &sim) {
    int count = 0;
    for (int i = 0; i < kGrainCount; ++i) {
      inside[i] = sim.damContains(sim.grain(i).x, sim.grain(i).y) ? 1 : 0;
      count += inside[i];
    }
    return count;
  }

  // Returns how many grains are still under the dam.
  int check(const SandSim &sim) {
    int count = 0;
    for (int i = 0; i < kGrainCount; ++i) {
      const bool now = sim.damContains(sim.grain(i).x, sim.grain(i).y);
      if (now) {
        TEST_ASSERT_TRUE_MESSAGE(inside[i] != 0, "a grain moved into the dam");
        ++count;
      }
      inside[i] = now ? 1 : 0;
    }
    return count;
  }
};

inline SandPalette testPalette() {
  SandPalette palette;
  palette.background = 0x0000;
  palette.wall = 0x8410;
  palette.peg = 0x4208;
  palette.pegGlow[0] = 0xFFFE;
  palette.pegGlow[1] = 0xCE79;
  palette.pegGlow[2] = 0x8C71;
  palette.grainRest[0] = 0xDEFB;
  palette.grainRest[1] = 0xB5B6;
  palette.grainRest[2] = 0x94B2;
  palette.grainMoving = 0xFFFF;
  palette.dam = 0x2104;
  return palette;
}

constexpr size_t kBlock = 240;  // lab::audio::kBlockFrames

struct Level {
  int peak = 0;
  double sumSquares = 0.0;
  size_t samples = 0;
  double rms() const { return samples == 0 ? 0.0 : std::sqrt(sumSquares / static_cast<double>(samples)); }
};

inline void renderInto(RainSynth &synth, size_t frames, Level &level, std::vector<int16_t> *keep = nullptr) {
  int16_t block[kBlock];
  while (frames > 0) {
    const size_t count = frames < kBlock ? frames : kBlock;
    synth.render(block, count);
    for (size_t i = 0; i < count; ++i) {
      const int magnitude = std::abs(static_cast<int>(block[i]));
      level.peak = magnitude > level.peak ? magnitude : level.peak;
      level.sumSquares += static_cast<double>(block[i]) * block[i];
    }
    level.samples += count;
    if (keep != nullptr) {
      keep->insert(keep->end(), block, block + count);
    }
    frames -= count;
  }
}

inline void assertSilent(RainSynth &synth, size_t frames) {
  Level level;
  renderInto(synth, frames, level);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, level.peak, "output is not exactly zero");
}

// Frequency of a decaying tone from its zero crossings.
inline float dominantHz(const std::vector<int16_t> &samples, size_t count) {
  int crossings = 0;
  size_t first = 0;
  size_t last = 0;
  for (size_t i = 1; i < count && i < samples.size(); ++i) {
    if ((samples[i - 1] < 0) != (samples[i] < 0)) {
      if (crossings == 0) {
        first = i;
      }
      last = i;
      ++crossings;
    }
  }
  if (crossings < 2) {
    return 0.0f;
  }
  return static_cast<float>(crossings - 1) * 0.5f * static_cast<float>(kSynthSampleRateHz) /
         static_cast<float>(last - first);
}

// Each file registers its own cases; test_main.cpp calls these in order.
void runSandTests();
void runTimerTests();
void runSynthTests();
void runArtifactTests();

}  // namespace rainstick_test
