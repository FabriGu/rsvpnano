#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/MotionMath.h"
#include "lab/core/Rng.h"
#include "lab/rainstick/core/Impact.h"

// Rainstick sand: a top view of the tube, driven by the LONG AXIS ONLY (no
// short-axis sign is needed, so an unknown IMU Y sign cannot break it).
// Arduino-free and deterministic for a given seed; host-tested in
// test/test_lab_rainstick. Every number a first flash may need to tune is a
// named constant in this header.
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

constexpr int kGrainCount = 2400;

// --- Time ------------------------------------------------------------------
constexpr int kSimHz = 90;
constexpr int kMaxStepsPerFrame = 6;       // catch-up cap per main-loop pass
constexpr uint32_t kMaxElapsedMs = 1000;   // a longer stall is simply dropped
constexpr float kStepMs = 1000.0f / static_cast<float>(kSimHz);

// --- Gravity and rest (all in g along the bar) ------------------------------
constexpr float kGravityTauMs = 80.0f;  // low-pass on the tilt input
// Dead zone. Below this nothing is mobile, ever: it has to sit above the
// accelerometer's zero-g offset or sand creeps on a flat table. THE knob to
// raise if it does.
constexpr float kRestG = 0.12f;
constexpr float kFullG = 0.50f;            // with kThresholdSpread: where every grain is loose
constexpr float kThresholdSpread = 0.8f;   // thresholds span kRestG .. kRestG + 0.8 * (kFullG - kRestG)
constexpr float kRestHysteresisG = 0.03f;  // a loose grain rests again this far below its threshold
constexpr float kMaxInputG = 1.5f;         // input clamp (a shake reads far more than 1 g)

// A loose grain advances one cell per step with this probability: its speed.
constexpr float kMoveProbMin = 0.45f;
constexpr float kMoveProbMax = 1.0f;
constexpr float kMoveProbFullG = 0.8f;  // tilt at which kMoveProbMax is reached

// Lane drift: of 128 steps, how many times a rolling grain tries a diagonal
// before going straight. Pegs sit on every third row only, so without this a
// lone grain is bumped off its first peg into a peg-free row and glides the
// rest of the bar in silence. Raise it for more notes per grain.
constexpr uint32_t kLaneDriftPer128 = 8;

// Face erosion: the chance per step, at kFullG, that a resting grain with open
// space downhill is knocked loose whatever its own threshold (it then rolls
// until resting sand or the tube end stops it). Scales linearly down to zero
// at kRestG. This is what keeps a slight tilt trickling instead of stopping
// once the few loose grains on the pile face have left. Lower it for a
// sparser trickle; 0 turns it off.
constexpr float kErodeProbFullG = 0.0005f;

// --- Impacts ---------------------------------------------------------------
constexpr int kMinRunCells = 3;          // shortest run that makes a peg sound
constexpr int kPileRunCells = 8;         // shortest run that makes a landing sound
constexpr int kMaxImpactsPerStep = 24;   // the rest only feed the noise bed
constexpr int kImpactEnergyBase = 48;    // energy of the shortest audible run
constexpr int kImpactEnergyPerRunCell = 6;

// --- Interaction -----------------------------------------------------------
constexpr int kScatterCells = 36;   // longest throw of one shake
constexpr int kDamRadiusCells = 7;  // finger dam

// --- Cell encoding (one byte per cell) --------------------------------------
constexpr uint8_t kCellEmpty = 0;
constexpr uint8_t kCellSolid = 1;       // tube wall or peg
constexpr uint8_t kCellGrainFirst = 2;  // 2, 3, 4 = the three grain shades
constexpr uint8_t kGrainShades = 3;
constexpr uint8_t kCellTypeMask = 0x07;
constexpr uint8_t kCellMovingBit = 0x40;  // the grain here moved at its last update
constexpr uint8_t kCellFlashBit = 0x80;   // impact flash, until clearFlashes()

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
constexpr uint8_t kGrainFlash = 0x02;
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

  // Walls, pegs, and all grains packed column by column against the x = 0 end.
  void reset(uint32_t seed);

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

  // Removes every impact flash. True when there was one (the caller owes the
  // screen one more frame to draw the grains normally again).
  bool clearFlashes();

  // Read access for the renderer and the tests. The grid is column-major so
  // one screen column is one contiguous run of kRows bytes.
  const uint8_t *column(int x) const { return grid_ + static_cast<size_t>(x) * kRows; }
  uint8_t cell(int x, int y) const { return grid_[index(x, y)]; }
  const Grain &grain(int i) const { return grains_[i]; }
  static bool pegAt(int x, int y);
  float meanX() const;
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
  void emitImpact(Grain &grain, uint8_t &cell, ImpactKind kind);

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
  int flashCount_ = 0;
  bool damActive_ = false;
  int damX_ = 0;
  int damY_ = 0;
};

}  // namespace lab::rainstick
