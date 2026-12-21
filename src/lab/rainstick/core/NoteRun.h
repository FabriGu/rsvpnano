#pragma once

#include <cstdint>

#include "lab/rainstick/core/Impact.h"

// A few notes the mode plays through the synth on a schedule (the timer's
// TIME UP run, a material preview). Arduino-free; host-tested.
namespace lab::rainstick {

// Note k is a Peg impact at x0 + dx * (k % period), k * gapMs after start.
struct NoteRun {
  uint16_t x0 = 0;
  uint16_t dx = 0;
  uint8_t period = 1;
  uint8_t count = 0;
  uint8_t energy = 0;
  uint16_t gapMs = 0;
};

class NoteSchedule {
 public:
  // Replaces whatever was playing.
  void start(const NoteRun &run, uint32_t nowMs) {
    run_ = run;
    startMs_ = nowMs;
    played_ = 0;
  }

  // The next note due by nowMs, if any; call until it returns false.
  bool next(uint32_t nowMs, Impact &out) {
    const int32_t elapsed = static_cast<int32_t>(nowMs - startMs_);
    if (played_ >= run_.count || run_.period == 0 || elapsed < 0 ||
        static_cast<uint32_t>(elapsed) < static_cast<uint32_t>(played_) * run_.gapMs) {
      return false;
    }
    out.xCell = static_cast<uint16_t>(run_.x0 + run_.dx * (played_ % run_.period));
    out.energy = run_.energy;
    out.kind = ImpactKind::Peg;
    ++played_;
    return true;
  }

  bool active() const { return played_ < run_.count; }

 private:
  NoteRun run_;
  uint32_t startMs_ = 0;
  uint8_t played_ = 0;
};

}  // namespace lab::rainstick
