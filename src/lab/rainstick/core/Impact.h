#pragma once

#include <cstdint>

// The only thing the sand simulation and the synthesiser share: one collision.
// The main loop copies these into RainSynth's lock-free ring; the audio task
// never sees the simulation itself.
namespace lab::rainstick {

// xCell runs 0 .. kImpactXCells - 1 along the bar (the sand grid's columns).
constexpr uint16_t kImpactXCells = 320;

enum class ImpactKind : uint8_t {
  Peg,   // a running grain struck a peg
  Pile,  // a running grain was stopped by the tube end or by resting sand
};

struct Impact {
  uint16_t xCell = 0;
  uint8_t energy = 0;  // 0..255, grows with how far the grain ran before the hit
  ImpactKind kind = ImpactKind::Peg;
};

}  // namespace lab::rainstick
