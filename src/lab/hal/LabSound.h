#pragma once

#include <Arduino.h>

#include "lab/core/Cues.h"
#include "lab/core/NoteSequencer.h"

// Cue sounds for modes that only need beeps and chimes: a queue of notes played
// through lab::audio. Main loop only.
namespace lab::sound {

// Starts the audio engine with the shared note sequencer. False (with a Serial
// message) when the speaker is unavailable; note() is then a harmless no-op.
bool begin();
// Idempotent; also called by the framework when a mode closes.
void end();
bool active();

// Queues a note / a silence. Returns false when not active or the queue is full.
bool note(uint16_t freqHz, uint16_t durMs, float amp = 0.6f,
          core::Wave wave = core::Wave::Sine);
bool rest(uint16_t durMs);
// Queues one palette cue (lab/core/Cues.h). False when not active or the queue
// is full. For fresh feedback over stale notes: clear() first, then cue().
bool cue(core::Cue c);
// Plays a cue synchronously without the engine task, at Lab Volume (cut at
// audio::kBlockingMaxMs, which every cue the reader uses fits). For the reader
// side, where no mode is open. False, with a Serial message, when the speaker
// is unavailable or the engine runs.
bool cueBlocking(core::Cue c);
// Drops everything queued and cuts the current note.
void clear();
// True when nothing is queued or sounding.
bool idle();
// Call every loop while active (feeds the audio engine's heartbeat).
void tick(uint32_t nowMs);

}  // namespace lab::sound
