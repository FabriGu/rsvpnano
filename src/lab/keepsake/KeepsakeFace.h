#pragma once

#include <Arduino.h>

#include <vector>

#include "lab/LabMode.h"
#include "lab/core/Rng.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/ShuffleBag.h"

namespace lab::keepsake {

// The "Quotes" standby screensaver: one of the reader's own kept sentences,
// still and dim, replaced every kQuoteDwellMs. begin() reads the card once;
// after that the face never touches it.
class KeepsakeFace final : public StandbyFace {
 public:
  bool begin(Host &host) override;
  void update(Host &host, uint32_t nowMs) override;
  void end() override;

 private:
  struct Quote {
    String text;
    String source;
  };
  static bool collect(void *ctx, const KeepRecord &record);
  void draw(Host &host);

  std::vector<Quote> quotes_;
  ShuffleBag bag_;
  core::Rng rng_;
  size_t eligibleSeen_ = 0;
  uint32_t lastDrawMs_ = 0;
  bool drawn_ = false;
};

}  // namespace lab::keepsake
