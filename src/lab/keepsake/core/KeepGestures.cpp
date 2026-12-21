#include "lab/keepsake/core/KeepGestures.h"

namespace lab::keepsake {

void KeepGestures::reset() {
  shake_.reset();
  knock_.reset();
  rest_.reset();
  onsetMs_ = 0;
  suppressed_ = false;
}

KeepGesture KeepGestures::feed(float ax, float ay, float az, uint32_t tMs, bool knockEnabled) {
  suppressed_ = false;

  // Both detectors see every sample, so their filters stay current whatever
  // the caller does with the result.
  const bool shook = shake_.feed(ax, ay, az, tMs);
  const bool knocked = knock_.feed(ax, ay, az, tMs) && knockEnabled;
  const bool wasRested = rest_.rested();
  rest_.onSample(shake_.lastHighPassG(), tMs);

  if (!shook && !knocked) {
    return KeepGesture::None;
  }
  if (!wasRested) {
    suppressed_ = true;  // the hand never stopped: the same shake, not a new one
    return KeepGesture::None;
  }
  // Whatever the caller makes of it (keep, swap, undo, refusal), the next
  // gesture waits for rest.
  rest_.onKeep(tMs);
  onsetMs_ = shook ? shake_.onsetMs() : knock_.onsetMs();
  return shook ? KeepGesture::Shake : KeepGesture::Knock;
}

}  // namespace lab::keepsake
