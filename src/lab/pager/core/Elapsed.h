#pragma once

#include <cstdint>

namespace lab::pager {

// How far in the "future" a stamp may be and still count as "just now".
constexpr uint32_t kElapsedFutureSlackMs = 0x10000u;  // ~65 s

// Milliseconds from thenMs to nowMs on the wrapping millis() clock, for the
// timeouts that delete things. An event stamped a little AFTER nowMs (two reads
// of the clock in one loop pass, in the other order) happened "just now": a
// plain unsigned nowMs - thenMs would call it 49 days old and expire it on the
// spot. Only the last kElapsedFutureSlackMs before a full wrap are read that
// way, so real ages up to ~49.7 days stay right (a desk display left in the
// Pager for weeks must not see a 25-day-old stamp as fresh).
inline uint32_t elapsedMs(uint32_t nowMs, uint32_t thenMs) {
  const uint32_t delta = nowMs - thenMs;
  return delta > 0u - kElapsedFutureSlackMs ? 0u : delta;
}

}  // namespace lab::pager
