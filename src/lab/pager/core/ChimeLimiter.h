#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

struct ChimeDecision {
  bool chime = false;  // play the arrival sound for this message
  bool burst = false;  // this message is part of a burst: collapse to "N NEW"
};

// Keeps a script that posts in a loop from turning the bar into an alarm:
// one chime per kChimeMinGapMs, and kBurstCount or more non-urgent messages
// inside kBurstWindowMs are reported as a burst. Urgent messages are not part
// of bursts and have their own, shorter gap.
class ChimeLimiter {
 public:
  ChimeDecision onMessage(bool urgent, uint32_t nowMs);
  void reset();

 private:
  uint32_t arrivals_[kBurstCount] = {};  // ring of the latest non-urgent arrivals
  size_t arrivalCount_ = 0;
  size_t arrivalHead_ = 0;
  uint32_t lastChimeMs_ = 0;
  uint32_t lastUrgentChimeMs_ = 0;
  bool hasChimed_ = false;
  bool hasUrgentChimed_ = false;
};

}  // namespace lab::pager
