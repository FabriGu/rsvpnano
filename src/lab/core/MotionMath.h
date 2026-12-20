#pragma once

#include <cmath>
#include <cstdint>

namespace lab::core {

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

inline float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline float length(const Vec3 &v) { return std::sqrt(dot(v, v)); }

// Unit vector, or {0, 0, 0} when the input is too short to have a direction.
inline Vec3 normalized(const Vec3 &v) {
  const float len = length(v);
  if (len < 1e-6f) {
    return Vec3{};
  }
  return Vec3{v.x / len, v.y / len, v.z / len};
}

inline float clampf(float value, float lo, float hi) {
  return value < lo ? lo : (value > hi ? hi : value);
}

// One-pole low-pass coefficient for a step of dtMs with time constant tauMs.
// Uses real elapsed time, so uneven sample spacing (display flushes) is handled.
inline float lowPassAlpha(float dtMs, float tauMs) {
  if (dtMs <= 0.0f) {
    return 0.0f;
  }
  if (tauMs <= 0.0f) {
    return 1.0f;
  }
  return dtMs / (tauMs + dtMs);
}

// Scalar low-pass that starts at its first input instead of ramping from zero.
class LowPass {
 public:
  float update(float input, float dtMs, float tauMs) {
    if (!primed_) {
      value_ = input;
      primed_ = true;
      return value_;
    }
    value_ += lowPassAlpha(dtMs, tauMs) * (input - value_);
    return value_;
  }

  void reset() { primed_ = false; value_ = 0.0f; }
  float value() const { return value_; }
  bool primed() const { return primed_; }

 private:
  float value_ = 0.0f;
  bool primed_ = false;
};

// Gravity estimate: per-axis low-pass of the accelerometer.
class GravityFilter {
 public:
  const Vec3 &update(float ax, float ay, float az, float dtMs, float tauMs) {
    if (!primed_) {
      value_ = Vec3{ax, ay, az};
      primed_ = true;
      return value_;
    }
    const float alpha = lowPassAlpha(dtMs, tauMs);
    value_.x += alpha * (ax - value_.x);
    value_.y += alpha * (ay - value_.y);
    value_.z += alpha * (az - value_.z);
    return value_;
  }

  void reset() { primed_ = false; value_ = Vec3{}; }
  const Vec3 &value() const { return value_; }
  bool primed() const { return primed_; }

 private:
  Vec3 value_;
  bool primed_ = false;
};

// Tilt of one axis out of the horizontal plane, in degrees (-90..90), from the
// gravity component along that axis and the total gravity magnitude.
inline float tiltDegrees(float axisG, float totalG) {
  if (totalG < 1e-6f) {
    return 0.0f;
  }
  const float ratio = clampf(axisG / totalG, -1.0f, 1.0f);
  return std::asin(ratio) * 57.29578f;
}

// Sign that turns the IMU X reading into "gravity toward +logical-x".
//
// Derivation (do not change without re-reading FocusTimer.cpp):
//  - FocusTimer::classify maps accel X >= +0.78 g to ShortSideA, which
//    portraitOrientationForShortSide maps to Board::UiOrientation::Portrait.
//  - Portrait is the identity mapping (logical == native), so with accel X
//    positive the native-row-0 end of the panel is up: things roll toward
//    higher native Y.
//  - LandscapeFlipped maps logical x to native y (logicalX = nativeY), so
//    there gravity toward +logical-x is +ax. Landscape mirrors it
//    (logicalX = 639 - nativeY), so there it is -ax.
//  - `flip` is the user's correction from Lab > Motion check (pref lab_xflip)
//    in case a unit is mounted the other way.
inline int longAxisSign(bool landscapeFlipped, bool flip) {
  const int sign = landscapeFlipped ? 1 : -1;
  return flip ? -sign : sign;
}

// Gravity component toward +logical-x, in g, from the raw IMU X reading.
inline float longAxisG(float ax, bool landscapeFlipped, bool flip) {
  return ax * static_cast<float>(longAxisSign(landscapeFlipped, flip));
}

}  // namespace lab::core
