#include "lab/keepsake/core/SwapWindow.h"

namespace lab::keepsake {

SwapAction SwapWindow::onGesture() {
  switch (state_) {
    case State::Idle:
      state_ = State::Pending;
      return SwapAction::Keep;
    case State::Pending:
      state_ = State::Swapped;
      return SwapAction::Swap;
    case State::Swapped:
      break;
  }
  state_ = State::Idle;
  return SwapAction::Undo;
}

bool SwapWindow::expired(uint32_t nowMs, bool gestureInProgress) {
  if (state_ == State::Idle || !swapWindowClosed(nowMs, openedMs_, gestureInProgress)) {
    return false;
  }
  state_ = State::Idle;
  return true;
}

}  // namespace lab::keepsake
