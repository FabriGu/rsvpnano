#pragma once

#include <cstdint>
#include <cstdlib>

namespace lab::core {

// Same thresholds as the app menus (App.cpp: kSwipeThresholdPx, kAxisBiasPx,
// kTapSlopPx), so Lab screens feel like every other list.
constexpr int kGestureSwipeThresholdPx = 40;
constexpr int kGestureAxisBiasPx = 12;
constexpr int kGestureTapSlopPx = 26;

// A tap that changes a stored setting must be a deliberate one: isTap alone
// has no time limit, so a thumb resting on the glass and then lifting counts.
// Slightly above Input's own 300 ms tap limit, measured on the same clock.
constexpr uint32_t kGestureDeliberateTapMaxMs = 350;

// A tap that lands within this long of a screen change was aimed at the old
// screen: ignore it (docs/lab-style.md section 5).
constexpr uint32_t kTapGuardMs = 300;

// Call screenChanged() on every screen change and ask accepts() before acting
// on a tap. Unsigned subtraction, so it survives millis() wrapping.
struct TapGuard {
  uint32_t changedMs = 0;
  void screenChanged(uint32_t now) { changedMs = now; }
  bool accepts(uint32_t now) const { return now - changedMs >= kTapGuardMs; }
};

// What a finished touch amounted to. Exactly one of isTap / isHSwipe / isVSwipe
// is true, or none (a drag that was neither).
struct TouchGesture {
  int dx = 0;
  int dy = 0;
  uint32_t durationMs = 0;
  bool isTap = false;
  bool isHSwipe = false;
  bool isVSwipe = false;
};

inline TouchGesture classifyRelease(int dx, int dy, uint32_t durationMs) {
  TouchGesture gesture;
  gesture.dx = dx;
  gesture.dy = dy;
  gesture.durationMs = durationMs;
  const int absDx = std::abs(dx);
  const int absDy = std::abs(dy);
  if (absDy >= kGestureSwipeThresholdPx && absDy > absDx + kGestureAxisBiasPx) {
    gesture.isVSwipe = true;
  } else if (absDx >= kGestureSwipeThresholdPx && absDx > absDy + kGestureAxisBiasPx) {
    gesture.isHSwipe = true;
  } else if (absDx <= kGestureTapSlopPx && absDy <= kGestureTapSlopPx) {
    gesture.isTap = true;
  }
  return gesture;
}

// A quick tap: within tap slop AND released within kGestureDeliberateTapMaxMs.
inline bool isDeliberateTap(const TouchGesture &gesture) {
  return gesture.isTap && gesture.durationMs <= kGestureDeliberateTapMaxMs;
}

// Tracks one finger from TouchStart to its release. Feed it the raw events and
// ask for the classification when the release gesture arrives.
class TouchTracker {
 public:
  void start(int x, int y, uint32_t nowMs) {
    active_ = true;
    startX_ = lastX_ = x;
    startY_ = lastY_ = y;
    startMs_ = nowMs;
  }

  void move(int x, int y) {
    if (!active_) {
      return;
    }
    lastX_ = x;
    lastY_ = y;
  }

  // Ends the touch. Returns an empty gesture when no touch was being tracked.
  TouchGesture release(int x, int y, uint32_t nowMs) {
    if (!active_) {
      return TouchGesture{};
    }
    move(x, y);
    active_ = false;
    return classifyRelease(lastX_ - startX_, lastY_ - startY_, nowMs - startMs_);
  }

  void cancel() { active_ = false; }

  bool active() const { return active_; }
  int dx() const { return lastX_ - startX_; }
  int dy() const { return lastY_ - startY_; }
  int x() const { return lastX_; }
  int y() const { return lastY_; }

  // How long the finger has been down; 0 when no touch is active.
  uint32_t heldMs(uint32_t nowMs) const { return active_ ? nowMs - startMs_ : 0; }

  // True while the finger has stayed within tap slop of where it landed.
  bool stationary() const {
    return active_ && std::abs(dx()) <= kGestureTapSlopPx && std::abs(dy()) <= kGestureTapSlopPx;
  }

 private:
  bool active_ = false;
  int startX_ = 0;
  int startY_ = 0;
  int lastX_ = 0;
  int lastY_ = 0;
  uint32_t startMs_ = 0;
};

}  // namespace lab::core
