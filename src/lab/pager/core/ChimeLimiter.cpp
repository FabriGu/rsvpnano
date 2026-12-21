#include "lab/pager/core/ChimeLimiter.h"

#include "lab/pager/core/Elapsed.h"

namespace lab::pager {

void ChimeLimiter::reset() { *this = ChimeLimiter{}; }

ChimeDecision ChimeLimiter::onMessage(bool urgent, uint32_t nowMs) {
  ChimeDecision decision;
  if (urgent) {
    if (!hasUrgentChimed_ || elapsedMs(nowMs, lastUrgentChimeMs_) >= kUrgentChimeMinGapMs) {
      decision.chime = true;
      hasUrgentChimed_ = true;
      lastUrgentChimeMs_ = nowMs;
    }
    return decision;
  }

  // With this message, the burst would be the last kBurstCount arrivals. Its
  // first one is kBurstCount - 1 back from here, which in a ring of
  // kBurstCount is the slot after the write position. If that one is still
  // inside the window, this message completes (or continues) a burst.
  if (arrivalCount_ >= kBurstCount - 1) {
    const size_t firstOfBurst = (arrivalHead_ + 1) % kBurstCount;
    decision.burst = elapsedMs(nowMs, arrivals_[firstOfBurst]) <= kBurstWindowMs;
  }
  arrivals_[arrivalHead_] = nowMs;
  arrivalHead_ = (arrivalHead_ + 1) % kBurstCount;
  if (arrivalCount_ < kBurstCount) {
    ++arrivalCount_;
  }

  decision.chime = allowChime(nowMs);
  return decision;
}

bool ChimeLimiter::allowChime(uint32_t nowMs) {
  if (hasChimed_ && elapsedMs(nowMs, lastChimeMs_) < kChimeMinGapMs) {
    return false;
  }
  hasChimed_ = true;
  lastChimeMs_ = nowMs;
  return true;
}

}  // namespace lab::pager
