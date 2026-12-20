#pragma once

#include <cstdint>

namespace lab::core {

// xorshift32: tiny, seedable, identical on host and device so simulations repeat.
class Rng {
 public:
  explicit Rng(uint32_t seed = 0x9E3779B9u) { reseed(seed); }

  void reseed(uint32_t seed) { state_ = seed != 0 ? seed : 0x9E3779B9u; }

  uint32_t next() {
    uint32_t x = state_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state_ = x;
    return x;
  }

  // Uniform in [0, bound). bound == 0 returns 0.
  uint32_t below(uint32_t bound) { return bound == 0 ? 0 : next() % bound; }

  // Uniform in [0, 1).
  float unit() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }

  // Uniform in [-1, 1).
  float bipolar() { return unit() * 2.0f - 1.0f; }

  bool chance(float probability) { return unit() < probability; }

  uint32_t state() const { return state_; }

 private:
  uint32_t state_ = 0x9E3779B9u;
};

}  // namespace lab::core
