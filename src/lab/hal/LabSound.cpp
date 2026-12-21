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

bool cue(core::Cue c) {
  if (!gActive) {
    return false;
  }
  size_t count = 0;
  const core::CueNote *notes = core::cueNotes(c, count);
  for (size_t i = 0; i < count; ++i) {
    const bool queued = notes[i].freqHz == 0
                            ? rest(notes[i].durMs)
                            : note(notes[i].freqHz, notes[i].durMs, notes[i].amp, notes[i].wave);
    if (!queued) {
      return false;
    }
  }
  return true;
}

bool cueBlocking(core::Cue c) {
  // Separate from gSequencer: that one belongs to the engine task.
  static core::NoteSequencer sequencer(audio::kSampleRateHz);
  sequencer.reset();
  size_t count = 0;
  const core::CueNote *notes = core::cueNotes(c, count);
  for (size_t i = 0; i < count; ++i) {
    core::Note value;
    value.freqHz = notes[i].freqHz;
    value.durMs = notes[i].durMs;
    value.amp = notes[i].amp;
    value.wave = notes[i].wave;
    sequencer.push(value);
  }
  const uint32_t durationMs = core::cueDurationMs(c);
  if (durationMs > audio::kBlockingMaxMs) {
    Serial.printf("[lab-sound] blocking cue %u is %lu ms, cut at %lu ms\n", static_cast<unsigned>(c),
                  static_cast<unsigned long>(durationMs),
                  static_cast<unsigned long>(audio::kBlockingMaxMs));
  }
  return audio::playBlocking(&core::NoteSequencer::renderThunk, &sequencer, durationMs);
}

void clear() { gSequencer.clear(); }

bool idle() { return !gActive || gSequencer.idle(); }

void tick(uint32_t nowMs) {
  if (gActive) {
    audio::heartbeat(nowMs);
  }
}

}  // namespace lab::sound
