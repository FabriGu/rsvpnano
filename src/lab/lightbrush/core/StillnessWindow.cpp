#include "lab/lightbrush/core/StillnessWindow.h"

#include <algorithm>
#include <cmath>

namespace lab::lightbrush {

void StillnessWindow::reset(uint32_t windowMs) {
  windowMs_ = windowMs;
  head_ = 0;
  count_ = 0;
}

void StillnessWindow::feed(float gx, float gy, float gz, uint32_t tMs) {
  // Nothing is known about the time inside a hole, so stillness starts over.
  if (count_ > 0 && tMs - entry(count_ - 1).tMs > kMaxSampleGapMs) {
    head_ = 0;
    count_ = 0;
  }
  if (count_ == kCapacity) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
  ring_[(head_ + count_) % kCapacity] = Entry{gx, gy, gz, tMs};
  ++count_;
  while (count_ > 1 && tMs - entry(0).tMs > windowMs_) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
}

float StillnessWindow::spreadDps() const {
  if (count_ == 0) {
    return 0.0f;
  }
  const Entry &first = entry(0);
  float lo[3] = {first.gx, first.gy, first.gz};
  float hi[3] = {first.gx, first.gy, first.gz};
  for (int i = 1; i < count_; ++i) {
    const Entry &e = entry(i);
    const float value[3] = {e.gx, e.gy, e.gz};
    for (int axis = 0; axis < 3; ++axis) {
      lo[axis] = std::min(lo[axis], value[axis]);
      hi[axis] = std::max(hi[axis], value[axis]);
    }
  }
  float spread = 0.0f;
  for (int axis = 0; axis < 3; ++axis) {
    spread = std::max(spread, hi[axis] - lo[axis]);
  }
  return spread;
}

bool StillnessWindow::still() const {
  if (count_ < kMinSamples) {
    return false;
  }
  const uint32_t spanMs = entry(count_ - 1).tMs - entry(0).tMs;
  const uint32_t needMs = windowMs_ > kCoverSlackMs ? windowMs_ - kCoverSlackMs : 0;
  // A full ring is as much history as there is room for.
  if (spanMs < needMs && count_ < kCapacity) {
    return false;
  }
  return spreadDps() <= kBiasMaxSpreadDps && driftDps() <= kBiasMaxDriftDps;
}

float StillnessWindow::driftDps() const {
  const int half = count_ / 2;
  if (half == 0) {
    return 0.0f;
  }
  // Samples arrive evenly enough (a hole restarts the window) that halving by
  // count halves the time.
  float older[3] = {0.0f, 0.0f, 0.0f};
  float newer[3] = {0.0f, 0.0f, 0.0f};
  for (int i = 0; i < half; ++i) {
    const Entry &a = entry(i);
    const Entry &b = entry(count_ - half + i);
    older[0] += a.gx;
    older[1] += a.gy;
    older[2] += a.gz;
    newer[0] += b.gx;
    newer[1] += b.gy;
    newer[2] += b.gz;
  }
  float drift = 0.0f;
  for (int axis = 0; axis < 3; ++axis) {
    const float delta = std::fabs(newer[axis] - older[axis]) / static_cast<float>(half);
    drift = std::max(drift, delta);
  }
  return drift;
}

core::Vec3 StillnessWindow::mean() const {
  core::Vec3 sum;
  if (count_ == 0) {
    return sum;
  }
  for (int i = 0; i < count_; ++i) {
    const Entry &e = entry(i);
    sum.x += e.gx;
    sum.y += e.gy;
    sum.z += e.gz;
  }
  const float scale = 1.0f / static_cast<float>(count_);
  return core::Vec3{sum.x * scale, sum.y * scale, sum.z * scale};
}

}  // namespace lab::lightbrush
