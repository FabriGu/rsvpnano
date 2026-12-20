#pragma once

#include <cstdint>

namespace lab::pager {

// Milliseconds from thenMs to nowMs on the wrapping millis() clock, for the
// timeouts that delete things. An event stamped a little AFTER nowMs (two reads
// of the clock in one loop pass, in the other order) happened "just now": a
// plain unsigned nowMs - thenMs would call it 49 days old and expire it on the
// spot. Only for spans far below 24 days; beyond that a real age reads as 0.
inline uint32_t elapsedMs(uint32_t nowMs, uint32_t thenMs) {
  const uint32_t delta = nowMs - thenMs;
  return delta > 0x7FFFFFFFu ? 0u : delta;
}

}  // namespace lab::pager
