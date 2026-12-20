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

  if (!wasRested && rest_.rested()) {
    // At rest again after a keep: listen for the correction from now on. The
    // shake detector has no way to end its dead time alone, so it starts over;
    // its gravity estimate is rebuilt from the next sample, and the bar is at
    // rest, so that sample is a good one.
    shake_.reset();
    knock_.clearRefractory();
  }

  if (!shook && !knocked) {
    return KeepGesture::None;
  }
  if (!wasRested) {
    suppressed_ = true;  // the hand never stopped: the same shake, not a new one
    return KeepGesture::None;
  }
  onsetMs_ = shook ? shake_.onsetMs() : knock_.onsetMs();
  return shook ? KeepGesture::Shake : KeepGesture::Knock;
}

}  // namespace lab::keepsake
