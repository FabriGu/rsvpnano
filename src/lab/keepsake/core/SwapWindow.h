#pragma once

#include <cstdint>

#include "lab/keepsake/core/Elapsed.h"
#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// What one gesture in the reader means, given the gestures before it.
enum class SwapAction : uint8_t {
  Keep,  // nothing pending: hold the sentence just read
  Swap,  // a keep is pending: the reader meant the sentence before it
  Undo,  // already swapped: keep neither, write nothing
};

// The pending keep is written when the swap window closes. The window is
// timed from the end of the confirmation (cue and replay), and stays open
// while a gesture is still forming, for at most kSwapGraceMs more: a gesture
// begun just inside the window still counts as part of it.
inline bool swapWindowClosed(uint32_t nowMs, uint32_t openedMs, bool gestureInProgress) {
  if (!elapsed(nowMs, openedMs, kSwapWindowMs)) {
    return false;
  }
  return !gestureInProgress || elapsed(nowMs, openedMs, kSwapWindowMs + kSwapGraceMs);
}

// Keep, then swap, then undo: the in-reader state machine. Nothing is on the
// card until the window closes, so an undo costs nothing.
class SwapWindow {
 public:
  enum class State : uint8_t { Idle, Pending, Swapped };

  // Advances on a recognised gesture. Keep from Idle, Swap from Pending, Undo
  // from Swapped (back to Idle, so a fourth gesture is a new Keep). A caller
  // whose keep or swap was refused calls reset().
  SwapAction onGesture();

  // (Re)starts the window: after a keep, and again after a swap, so the undo
  // gets the whole window.
  void open(uint32_t nowMs) { openedMs_ = nowMs; }

  // True once, when a pending window closes (swapWindowClosed); it is then Idle.
  bool expired(uint32_t nowMs, bool gestureInProgress = false);

  void reset() { state_ = State::Idle; }
  State state() const { return state_; }
  bool pending() const { return state_ != State::Idle; }

 private:
  State state_ = State::Idle;
  uint32_t openedMs_ = 0;
};

}  // namespace lab::keepsake
