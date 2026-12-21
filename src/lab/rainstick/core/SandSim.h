#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/core/Rng.h"
#include "lab/rainstick/core/Impact.h"
#include "lab/rainstick/core/RainstickTuning.h"

// Rainstick sand: a top view of the tube, driven by the LONG AXIS ONLY (no
// short-axis sign is needed, so an unknown IMU Y sign cannot break it).
// Arduino-free and deterministic for a given seed; host-tested in
// test/test_lab_rainstick. Every number a first flash may need to tune is in
// RainstickTuning.h.
namespace lab::rainstick {

// --- Grid ------------------------------------------------------------------
constexpr int kCols = 320;
constexpr int kRows = 86;   // rows 0 and kRows - 1 are the tube walls
constexpr int kCellPx = 2;  // 320 x 86 cells of 2 px = the 640 x 172 screen

// Pegs: a staggered lattice of single cells.
constexpr int kPegSpacingX = 8;
constexpr int kPegSpacingY = 6;
constexpr int kPegStaggerRows = 3;    // odd peg columns sit this many rows lower
constexpr int kPegEndMarginCols = 6;  // no pegs in the first / last columns
constexpr int kPegFirstRow = 3;
constexpr int kPegWallGapRows = 2;    // free rows kept between a peg and a wall

// Peg glow: one byte per peg slot, 255 when struck, faded by decayGlow().
// Slot (x / kPegSpacingX, y / kPegSpacingY): every peg has its own.
constexpr int kPegSlotCols = kCols / kPegSpacingX + 1;  // 41
constexpr int kPegSlotRows = kRows / kPegSpacingY + 1;  // 15
constexpr int kPegSlots = kPegSlotCols * kPegSlotRows;  // 615 bytes

constexpr int kGrainCount = 2400;

// Sand timer neck: a wall across the tube at mid-bar, rows 1..kRows - 2,
// overriding the pegs there. Grains cross it only through meterNeck(), which
// lets them through nearest kNeckRow first (the hole of the hourglass).
constexpr int kNeckCol = 160;
constexpr int kNeckRow = 43;

// --- Time ------------------------------------------------------------------
constexpr int kSimHz = 90;
constexpr int kMaxStepsPerFrame = 6;       // catch-up cap per main-loop pass
constexpr uint32_t kMaxElapsedMs = 1000;   // a longer stall is simply dropped
constexpr float kStepMs = 1000.0f / static_cast<float>(kSimHz);

// --- Cell encoding (one byte per cell) --------------------------------------
constexpr uint8_t kCellEmpty = 0;
constexpr uint8_t kCellSolid = 1;       // tube wall or peg
constexpr uint8_t kCellGrainFirst = 2;  // 2, 3, 4 = the three grain shades
constexpr uint8_t kGrainShades = 3;
constexpr uint8_t kCellTypeMask = 0x07;
constexpr uint8_t kCellMovingBit = 0x40;  // the grain here moved at its last update

static_assert(kCols == kImpactXCells, "Impact::xCell range must match the grid");
static_assert(kRows <= 255 && kCols <= 65535, "Grain coordinates are uint8 / uint16");

struct Grain {
  uint16_t x = 0;
  uint8_t y = 0;
  uint8_t run = 0;        // consecutive cells moved without being stopped (saturates)
  uint8_t threshold = 0;  // 0..255: where in the threshold span this grain lets go
  uint8_t flags = 0;
};

constexpr uint8_t kGrainMobile = 0x01;   // loose by its own threshold
constexpr uint8_t kGrainCarried = 0x04;  // eroded off the pile face: rolls until stopped hard

// Fixed-rate stepping from real elapsed milliseconds: how many simulation
// steps a main-loop pass owes. Catch-up is capped, and whatever is beyond the
// cap is dropped, so a slow frame can never snowball.
class StepClock {
 public:
  int advance(uint32_t elapsedMs) {
    if (elapsedMs > kMaxElapsedMs) {
      elapsedMs = kMaxElapsedMs;
    }
    accumulated_ += elapsedMs * static_cast<uint32_t>(kSimHz);  // thousandths of a step
    uint32_t steps = accumulated_ / 1000u;
    if (steps > static_cast<uint32_t>(kMaxStepsPerFrame)) {
      dropped_ += steps - static_cast<uint32_t>(kMaxStepsPerFrame);
      steps = static_cast<uint32_t>(kMaxStepsPerFrame);
      accumulated_ = 0;
    } else {
      accumulated_ -= steps * 1000u;
    }
    return static_cast<int>(steps);
  }

  void reset() {
    accumulated_ = 0;
    dropped_ = 0;
  }
  uint32_t droppedSteps() const { return dropped_; }

 private:
  uint32_t accumulated_ = 0;
  uint32_t dropped_ = 0;
};

// The simulation. It owns no memory: the caller lends a grid and a grain
// array (about 42 KB together) with attach() and takes them back with
// detach(). Every call is a safe no-op while nothing is attached.
class SandSim {
 public:
  static constexpr size_t kGridBytes = static_cast<size_t>(kCols) * kRows;
  static constexpr size_t kGrainBytes = static_cast<size_t>(kGrainCount) * sizeof(Grain);

  void attach(uint8_t *grid, Grain *grains);
  void detach();
  bool attached() const { return grid_ != nullptr && grains_ != nullptr; }

  // Walls, pegs, and all grains packed column by column against the x = 0 end
  // (about 29 columns, all left of the neck). neck adds the timer wall.
  void reset(uint32_t seed, bool neck = false);
  bool neckActive() const { return neck_; }

  // Moves one grain through the neck toward +x (dir 1) or -x (dir -1): the
  // grain in column kNeckCol - dir nearest kNeckRow goes to column
  // kNeckCol + dir, same row if open, else the nearest open row. It arrives
  // loose (carried). False when there is no grain or no room.
  bool meterNeck(int dir);
  // Grains with x below this column.
  int countBelowX(int x) const;

  // One fixed step of 1 / kSimHz s. inputG is gravity toward +x in g, raw: the
  // low-pass is in here.
  void step(float inputG);

  // A shake: every grain is thrown in a random direction, over other grains,
  // to the farthest free cell within a random reach of up to kScatterCells.
  // Walls, pegs and the dam stop a throw. Returns how many grains ended up
  // somewhere else.
  int scatter();

  // Finger dam: a disc no grain may enter. Grains already under it may leave
  // (they keep moving inside the disc until they are out).
  void setDam(int cellX, int cellY);
  void clearDam();
  bool damActive() const { return damActive_; }
  int damX() const { return damX_; }
  int damY() const { return damY_; }
  bool damContains(int x, int y) const {
    if (!damActive_) {
      return false;
    }
    const int dx = x - damX_;
    const int dy = y - damY_;
    return dx * dx + dy * dy <= kDamRadiusCells * kDamRadiusCells;
  }

  // Results of the last step().
  const Impact *impacts() const { return impacts_; }
  int impactCount() const { return impactCount_; }
  uint32_t impactOverflow() const { return impactOverflow_; }  // impacts beyond the cap
  int movedLastStep() const { return moved_; }
  int mobileCount() const { return mobile_; }  // grains loose by their own threshold (eroded ones not counted)
  float gravity() const { return gravity_.value(); }  // the smoothed tilt, in g

  // Read access for the renderer and the tests. The grid is column-major so
  // one screen column is one contiguous run of kRows bytes.
  const uint8_t *column(int x) const { return grid_ + static_cast<size_t>(x) * kRows; }
  uint8_t cell(int x, int y) const { return grid_[index(x, y)]; }
  const Grain &grain(int i) const { return grains_[i]; }
  static bool pegAt(int x, int y);
  float meanX() const;

  // Peg glow (0 for a cell that is not a peg). A Peg impact lights the peg it
  // struck; Pile impacts light nothing.
  static int glowSlot(int x, int y) { return (x / kPegSpacingX) * kPegSlotRows + y / kPegSpacingY; }
  uint8_t pegGlow(int x, int y) const;
  bool glowing() const { return glowing_; }  // any glow above 0
  // Fades every glow by step (saturating). True while any glow is above 0.
  bool decayGlow(uint8_t step);
  // Lights the peg nearest a cell (a tap plucks it).
  void glowNearest(int cellX, int cellY);
  uint32_t checksum() const;

 private:
  static size_t index(int x, int y) { return static_cast<size_t>(x) * kRows + static_cast<size_t>(y); }
  // In range and empty; the dam is not considered.
  bool isOpen(int x, int y) const {
    return x >= 0 && x < kCols && (grid_[index(x, y)] & kCellTypeMask) == kCellEmpty;
  }
  // A cell a grain may move into. The dam only stops grains that are outside
  // it: underDam says the grain's own cell is inside the disc.
  bool canEnter(int x, int y, bool underDam) const {
    return isOpen(x, y) && (underDam || !damContains(x, y));
  }
  void emitImpact(const Grain &grain, ImpactKind kind, int struckX, int struckY);

  uint8_t *grid_ = nullptr;
  Grain *grains_ = nullptr;
  core::Rng rng_;
  core::LowPass gravity_;
  uint32_t stepIndex_ = 0;
  Impact impacts_[kMaxImpactsPerStep];
  int impactCount_ = 0;
  uint32_t impactOverflow_ = 0;
  int moved_ = 0;
  int mobile_ = 0;
  uint8_t pegGlow_[kPegSlots] = {};
  bool glowing_ = false;
  bool neck_ = false;
  bool damActive_ = false;
  int damX_ = 0;
  int damY_ = 0;
};

}  // namespace lab::rainstick
