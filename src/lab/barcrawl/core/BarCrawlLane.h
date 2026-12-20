#pragma once

#include <cstdint>

#include "lab/barcrawl/core/BarCrawlGame.h"

namespace lab::barcrawl {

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
  uint16_t boulder = 0;     // themeDim
  uint16_t gate = 0;        // themeWord
  uint16_t collapse = 0;    // themeDim hatch
  uint16_t ghost = 0;       // dim outline
  uint16_t bright = 0;      // poke bracket, kill mark, particles, edges
  uint16_t flash = 0;       // lane background during a quake
};

// Builds the lane one column at a time straight from the entity array: no
// frame buffer, no heap. prepare() once per frame, then column() for each x
// (this is what DisplayManager::flushColumnsDirect calls).
//
// Shapes, top row first (rows = lane height):
//   hero      full-height slab with a 2 px notch on its leading side
//   walker    half-height saw-tooth columns standing on the floor (quarter height while stunned)
//   lava      floor bar: 20% dithered embers (off), 60% flickering (warn),
//             100% with moving gaps (live)
//   boulder   20 px block with clipped corners, centred on the lane's middle
//   exit      full-height dashed gate that blinks
//   collapse  diagonal hatch from the left edge with a solid leading edge
//   ghost     2 px outline of a hero slab
//   poke      a short bright bracket on each side of the hero at poke reach
//   quake     the whole lane background flashes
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
    uint8_t state = 0;  // lava: LavaState; walker: 1 = stunned
  };

  LanePalette palette_;
  Item items_[kMaxEntities];
  int itemCount_ = 0;
  bool heroVisible_ = false;
  int heroLeft_ = 0;
  bool ghostVisible_ = false;
  int ghostLeft_ = 0;
  int wallX_ = 0;
  int wipeX_ = -1;
  bool flash_ = false;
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
