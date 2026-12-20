#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/Rng.h"
#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// Hands out the numbers 0..count-1 in random order, every one once before any
// comes round again, and never the same one twice in a row across a reshuffle.
// For the Quotes standby face: no quote repeats until all have been shown.
class ShuffleBag {
 public:
  void reset(size_t count, uint32_t seed) {
    count_ = count > kFaceMaxQuotes ? kFaceMaxQuotes : count;
    rng_.reseed(seed);
    position_ = count_;  // forces a shuffle on the first next()
    hasLast_ = false;
  }

  size_t count() const { return count_; }

  // 0 when the bag is empty.
  size_t next() {
    if (count_ == 0) {
      return 0;
    }
    if (position_ >= count_) {
      shuffle();
    }
    last_ = order_[position_++];
    hasLast_ = true;
    return last_;
  }

 private:
  void shuffle() {
    for (size_t i = 0; i < count_; ++i) {
      order_[i] = static_cast<uint8_t>(i);
    }
    for (size_t i = count_; i > 1; --i) {  // Fisher-Yates
      const size_t j = rng_.below(static_cast<uint32_t>(i));
      const uint8_t swap = order_[i - 1];
      order_[i - 1] = order_[j];
      order_[j] = swap;
    }
    if (hasLast_ && count_ > 1 && order_[0] == last_) {
      const uint8_t swap = order_[0];
      order_[0] = order_[count_ - 1];
      order_[count_ - 1] = swap;
    }
    position_ = 0;
  }

  core::Rng rng_;
  uint8_t order_[kFaceMaxQuotes] = {};
  size_t count_ = 0;
  size_t position_ = 0;
  uint8_t last_ = 0;
  bool hasLast_ = false;
};

static_assert(kFaceMaxQuotes <= 256, "ShuffleBag stores positions in a byte");

}  // namespace lab::keepsake
