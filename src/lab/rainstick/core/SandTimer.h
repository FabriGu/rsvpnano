#pragma once

#include <cstdint>

#include "lab/rainstick/core/RainstickTuning.h"
#include "lab/rainstick/core/SandSim.h"

// The sand timer: with the neck in the tube, one grain is let through every
// durationMs / kGrainCount while the bar stands tipped, so the uphill side
// empties in durationMs. Turn the bar over to run it again. Pure and
// Arduino-free: the mode feeds it the tilt and the sand, and moves the grains
// it asks for with SandSim::meterNeck().
namespace lab::rainstick {

enum class TimerState : uint8_t {
  Off,      // configured with 0
  Idle,     // never run yet, not tipped (or tipped with nothing uphill)
  Running,  // tipped at least kTimerTipG with sand uphill
  Paused,   // was running, now flatter than kTimerTipG
  Done,     // the uphill side emptied; left only by turning the bar over
};

class SandTimer {
 public:
  struct Step {
    int meterDir = 0;  // +1: grains go toward +x, -1: toward -x, 0: none
    int meters = 0;    // grains to let through now, 0..kTimerMaxMeters
    bool done = false; // true for exactly the update that emptied the uphill side
  };

  // 0 turns the timer off.
  void configure(uint32_t durationMs);

  // g: the smoothed tilt toward +x. Downhill is +x when g > 0, so the uphill
  // side is then the left one (grainsLeftOfNeck) and grains meter toward +x.
  Step update(float g, int grainsLeftOfNeck, uint32_t nowMs);
  // Back after a stretch of no updates the timer should not count (the options
  // list): the next interval starts now, nothing is metered for the time away.
  void resume(uint32_t nowMs) { lastMeterMs_ = nowMs; }

  // The last update saw the bar tipped past kTimerTipG with nothing uphill:
  // stood on end the wrong way up.
  bool tippedEmpty() const { return tippedEmpty_; }

  TimerState state() const { return state_; }
  uint32_t durationMs() const { return durationMs_; }
  uint32_t intervalMs() const { return intervalMs_; }
  // The sand still uphill on the side last run, times the interval. Before any
  // run, the side holding more sand.
  uint32_t remainingMs() const;

 private:
  TimerState state_ = TimerState::Off;
  uint32_t durationMs_ = 0;
  uint32_t intervalMs_ = 0;
  uint32_t lastMeterMs_ = 0;
  int runDir_ = 0;  // 0 before the first run
  int lastLeft_ = 0;
  bool tippedEmpty_ = false;
};

}  // namespace lab::rainstick
