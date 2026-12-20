#pragma once

#include <cstdint>

namespace lab::keepsake {

// True once `durationMs` has passed since `sinceMs` on the millis() clock.
//
// The loop hands every update() the time it read at the top of the loop, but a
// stamp taken with millis() in the middle of that loop (after a beep, a book
// load, a redraw) is a little LATER than it. A plain unsigned `now - since`
// then wraps to four billion and reads as "long ago". The signed difference
// reads it as "not yet", and also survives the 49-day millis() wrap.
// Durations must be under 2^31 ms (24 days).
inline bool elapsed(uint32_t nowMs, uint32_t sinceMs, uint32_t durationMs) {
  return static_cast<int32_t>(nowMs - sinceMs) >= static_cast<int32_t>(durationMs);
}

}  // namespace lab::keepsake
