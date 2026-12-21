#pragma once

#include <cstdint>

#include "lab/barcrawl/core/BarCrawlGame.h"

namespace lab::barcrawl {

// Lane shapes (identity is coded by shape and height, never hue alone). Public
// so the host tests can measure the silhouettes.
constexpr int kLaneRows = 112;       // the lane band's height on the 172 px screen
constexpr int kHeroNotchRow = 24;    // 2 px notch on the hero's leading side
constexpr int kHeroNotchH = 2;
constexpr int kHeroNotchFromCol = 4; // columns from the trailing edge with no notch
constexpr int kWalkerHeightPct = 50; // tallest saw tooth
constexpr int kWalkerToothCols = 5;
constexpr int kWalkerToothStepPx = 4;
constexpr int kWalkerChargePx = 4;   // a charging walker's teeth stand this much taller
constexpr int kLavaOffHeightPct = 20;   // dim embers
constexpr int kLavaWarnHeightPct = 60;  // flickering
constexpr int kLavaLiveHeightPct = 100;
constexpr int kLavaFlickerPx = 8;
constexpr uint16_t kLavaFlickerMs = 66;
constexpr int kBoulderHeightPct = 40;   // block standing on the floor
constexpr int kGateW = 6;
constexpr int kGateDashPx = 6;
constexpr uint16_t kGateBlinkMs = 300;
constexpr int kGhostOutlinePx = 2;
constexpr int kPokeBracketH = 32;
constexpr int kPokeBracketArmPx = 6;
constexpr int kFloorPx = 2;
constexpr int kParticleCount = 12;
constexpr uint16_t kCollapseTellMs = 500;      // before kCollapseStartMs: the left edge blinks
constexpr uint16_t kCollapseTellBlinkMs = 150;
constexpr int kCollapseTellCols = 2;

// Colours for the lane, already in whatever pixel format the caller's buffer
// uses (the mode passes DisplayManager::toPanel values). Identity never rests
// on these: every kind has its own shape and height, so the lane still reads
// when all of them are the same amber.
struct LanePalette {
  uint16_t background = 0;
  uint16_t hero = 0;        // themeWord
  uint16_t walker = 0;      // themeFocus
  uint16_t lava = 0;        // themeFocus
  uint16_t ember = 0;       // themeDim: lava that is off, the floor line
  uint16_t boulder = 0;     // themeWord
  uint16_t gate = 0;        // themeWord
  uint16_t collapse = 0;    // themeDim hatch
  uint16_t ghost = 0;       // dim outline
  uint16_t bright = 0;      // poke bracket, kill mark, particles, edges, collapse tell
};

// Builds the lane one column at a time straight from the entity array: no
// frame buffer, no heap. prepare() once per frame, then column() for each x
// (this is what DisplayManager::flushColumnsDirect calls).
//
// Shapes, top row first (rows = lane height):
//   hero      full-height slab with a 2 px notch on the side it faces
//   walker    half-height saw-tooth columns standing on the floor (4 px taller charging)
//   lava      floor bar: 20% dithered embers (off), 60% flickering (warn),
//             100% with moving gaps (live)
//   boulder   20 px block with clipped corners, standing on the floor
//   exit      full-height dashed gate that blinks
//   collapse  diagonal hatch from the left edge with a solid leading edge; for
//             kCollapseTellMs before it starts, the two leftmost columns blink
//   ghost     2 px outline of a hero slab
//   poke      a short bright bracket on each side of the hero at poke reach
//   kill      a small hollow box where the walker was
//   death     a burst of 3 px particles; clear = a curtain wiped in from the exit
class Lane {
 public:
  void prepare(const Game &game, const LanePalette &palette, uint32_t animMs, bool ghostVisible,
               float ghostX);
  // Fills out[0..rows) for logical column x; out[0] is the top row.
  void column(int x, int rows, uint16_t *out) const;

 private:
  struct Item {
    EntityKind kind = EntityKind::None;
    int16_t left = 0;
    int16_t right = 0;
    uint8_t state = 0;  // lava: LavaState; walker: 1 = charging
  };

  LanePalette palette_;
  Item items_[kMaxEntities];
  int itemCount_ = 0;
  bool heroVisible_ = false;
  int heroLeft_ = 0;
  int8_t heroFacing_ = 1;
  bool ghostVisible_ = false;
  int ghostLeft_ = 0;
  int wallX_ = 0;
  int wipeX_ = -1;
  bool collapseTell_ = false;
  bool flicker_ = false;
  int gatePhase_ = 0;
  int emberShift_ = 0;
  int bubbleShift_ = 0;
  bool pokeVisible_ = false;
  int pokeCenter_ = 0;
  bool killMarkVisible_ = false;
  int killMarkX_ = 0;
  int particleCount_ = 0;
  int16_t particleX_[kParticleCount] = {};
  int16_t particleDy_[kParticleCount] = {};  // rows below the lane's middle
};

}  // namespace lab::barcrawl
