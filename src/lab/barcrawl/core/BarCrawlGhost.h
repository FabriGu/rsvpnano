#pragma once

#include <cstdint>

#include "lab/barcrawl/core/BarCrawlTuning.h"

namespace lab::barcrawl {

// Where the hero was during one run, sampled every kGhostSampleMs of play
// time (the run clock without death penalties). Fixed RAM buffer, never
// persisted: the ghost is the best run of this session only.
class GhostTrack {
 public:
  void clear() { count_ = 0; }
  int size() const { return count_; }

  // Call every frame while playing. Stores one sample per slot; a run longer
  // than the buffer simply stops recording.
  void record(uint32_t playMs, uint8_t corridorIndex, float heroX) {
    const uint32_t slot = playMs / kGhostSampleMs;
    const uint16_t packed = pack(corridorIndex, heroX);
    while (count_ < kGhostMaxSamples && static_cast<uint32_t>(count_) <= slot) {
      samples_[count_++] = packed;
    }
  }

  // The ghost's hero left edge at playMs, if it is in this corridor. False
  // when it is in another corridor or its run was already over.
  bool lookup(uint32_t playMs, uint8_t corridorIndex, float &heroX) const {
    const uint32_t slot = playMs / kGhostSampleMs;
    if (slot >= static_cast<uint32_t>(count_)) {
      return false;
    }
    const uint16_t now = samples_[slot];
    if (corridorOf(now) != (corridorIndex & 0x3F)) {
      return false;
    }
    heroX = xOf(now);
    if (slot + 1 < static_cast<uint32_t>(count_)) {
      const uint16_t next = samples_[slot + 1];
      const float nextX = xOf(next);
      // Glide between samples, but not across a death (a jump back to the start).
      if (corridorOf(next) == corridorOf(now) && nextX - heroX < kGhostMaxGlidePx &&
          heroX - nextX < kGhostMaxGlidePx) {
        const float t = static_cast<float>(playMs % kGhostSampleMs) /
                        static_cast<float>(kGhostSampleMs);
        heroX += (nextX - heroX) * t;
      }
    }
    return true;
  }

 private:
  static constexpr float kGhostMaxGlidePx = 60.0f;

  // 10 bits of x (0..1023), 6 bits of corridor index.
  static uint16_t pack(uint8_t corridorIndex, float heroX) {
    const int x = heroX < 0.0f ? 0 : (heroX > 1023.0f ? 1023 : static_cast<int>(heroX + 0.5f));
    return static_cast<uint16_t>((static_cast<uint16_t>(corridorIndex & 0x3F) << 10) | x);
  }
  static uint8_t corridorOf(uint16_t packed) { return static_cast<uint8_t>(packed >> 10); }
  static float xOf(uint16_t packed) { return static_cast<float>(packed & 0x3FF); }

  uint16_t samples_[kGhostMaxSamples] = {};
  int count_ = 0;
};

// The best run of this session on one set of corridors (the day's), RAM only.
class SessionGhost {
 public:
  // The track to race on these corridors, or nullptr.
  const GhostTrack *raceFor(uint32_t seed) const { return valid_ && seed_ == seed ? &best_ : nullptr; }

  // A finished run on these corridors: kept when it is the first on them or
  // the fastest. Returns the session best on them.
  uint32_t offer(uint32_t seed, uint32_t runMs, const GhostTrack &track) {
    if (!valid_ || seed_ != seed || runMs < bestMs_) {
      best_ = track;
      bestMs_ = runMs;
      seed_ = seed;
      valid_ = true;
    }
    return bestMs_;
  }

 private:
  GhostTrack best_;
  bool valid_ = false;
  uint32_t seed_ = 0;
  uint32_t bestMs_ = 0;
};

}  // namespace lab::barcrawl
