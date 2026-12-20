#pragma once

#include <cstdint>

#include "lab/lightbrush/core/LightBrushTuning.h"

namespace lab::lightbrush {

// Limits how often the slit is redrawn: at most kMaxColumnsPerSec, and never
// faster than the panel has been measured to take. Columns are not queued; the
// caller shows whatever column is current when a redraw is due.
class ColumnPacer {
 public:
  void reset() {
    hasShown_ = false;
    lastStartUs_ = 0;
    flushUs_ = 0;
  }

  // Smallest time between the starts of two redraws.
  uint32_t periodUs() const { return flushUs_ > kMinColumnPeriodUs ? flushUs_ : kMinColumnPeriodUs; }

  bool due(uint32_t nowUs) const { return !hasShown_ || nowUs - lastStartUs_ >= periodUs(); }

  // Call after a redraw with when it started and how long it took.
  void shown(uint32_t startUs, uint32_t flushUs) {
    hasShown_ = true;
    lastStartUs_ = startUs;
    flushUs_ = flushUs;
  }

  uint32_t lastFlushUs() const { return flushUs_; }

 private:
  bool hasShown_ = false;
  uint32_t lastStartUs_ = 0;
  uint32_t flushUs_ = 0;
};

}  // namespace lab::lightbrush
