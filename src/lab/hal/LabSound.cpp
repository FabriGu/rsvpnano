#include "lab/hal/LabSound.h"

#include "lab/hal/AudioEngine.h"

namespace lab::sound {

namespace {

core::NoteSequencer gSequencer(audio::kSampleRateHz);
bool gActive = false;

}  // namespace

bool begin() {
  if (gActive) {
    return true;
  }
  gActive = audio::start(&core::NoteSequencer::renderThunk, &gSequencer);
  return gActive;
}

void end() {
  if (!gActive) {
    return;
  }
  gActive = false;
  audio::stop();
  // The task has stopped, so nothing is reading the queue: empty it here
  // rather than with clear(), which would also drop the first note queued
  // after the next begin().
  gSequencer.reset();
}

bool active() { return gActive; }

bool note(uint16_t freqHz, uint16_t durMs, float amp, core::Wave wave) {
  if (!gActive) {
    return false;
  }
  core::Note value;
  value.freqHz = freqHz;
  value.durMs = durMs;
  value.amp = amp;
  value.wave = wave;
  return gSequencer.push(value);
}

bool rest(uint16_t durMs) { return note(0, durMs, 0.0f, core::Wave::Sine); }

void clear() { gSequencer.clear(); }

bool idle() { return !gActive || gSequencer.idle(); }

void tick(uint32_t nowMs) {
  if (gActive) {
    audio::heartbeat(nowMs);
  }
}

}  // namespace lab::sound
