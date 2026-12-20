#pragma once

#include <cmath>

#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

constexpr float kDegToRad = 0.01745329252f;

inline float clampSweepDeg(float sweepDeg) {
  return sweepDeg < kSweepDegMin ? kSweepDegMin : (sweepDeg > kSweepDegMax ? kSweepDegMax : sweepDeg);
}

// How far across the photo the wand is, 0..1, after sweeping thetaDeg of a
// sweepDeg arc centred on the camera axis.
//
// The wand travels on a circle around the person holding it, and the camera
// sees that circle side-on: the horizontal position in the photo goes with the
// SINE of the angle from the camera axis, not with the angle. Mapping columns
// through this keeps them evenly spaced in the picture instead of bunching up
// at both ends of the swing.
inline float arcFraction(float thetaDeg, float sweepDeg) {
  const float sweep = clampSweepDeg(sweepDeg);
  const float theta = thetaDeg < 0.0f ? 0.0f : (thetaDeg > sweep ? sweep : thetaDeg);
  const float half = 0.5f * sweep * kDegToRad;
  const float sinHalf = std::sin(half);
  return (std::sin(theta * kDegToRad - half) + sinHalf) / (2.0f * sinHalf);
}

// Column 0..columns-1 for a swept angle; 0 at theta 0, columns-1 at the full
// sweep. Returns 0 when there are no columns.
inline int arcColumn(float thetaDeg, float sweepDeg, int columns) {
  if (columns <= 0) {
    return 0;
  }
  const int column = static_cast<int>(std::floor(static_cast<float>(columns) * arcFraction(thetaDeg, sweepDeg)));
  return column < 0 ? 0 : (column >= columns ? columns - 1 : column);
}

}  // namespace lab::lightbrush
