#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/NoteSequencer.h"

// The Lab's shared sound palette (docs/lab-style.md section 6). Arduino-free.
// Play one with lab::sound::cue(c) inside a mode, or lab::sound::cueBlocking(c)
// from the reader. One cue per event.
namespace lab::core {

enum class Cue : uint8_t {
  Tick,          // touch acknowledgement, menu move, abort
  Confirm,       // a choice registered, an answer sent, a keep (also the reader cue)
  Refused,       // not allowed now
  Chime,         // something arrived
  Urgent,        // needs attention now
  Beat,          // countdown step, volume test
  Go,            // countdown end
  Success,       // a win
  SuccessShort,  // a smaller win: the first three notes of Success
  Done,          // a neutral end
  Error,         // a failure (replaces the 220 Hz buzz and the 300 Hz sine death)
};

// freqHz 0 is a rest of durMs.
struct CueNote {
  uint16_t freqHz;
  uint16_t durMs;
  float amp;
  Wave wave;
};

constexpr float kCueAmp = 0.5f;
constexpr float kCueAmpUrgent = 0.8f;
constexpr float kCueAmpTick = 0.4f;
// The speaker cannot play a low sine: anything below this is a square.
constexpr uint16_t kCueSquareBelowHz = 300;

namespace cuetables {

constexpr CueNote kTick[] = {{1800, 30, kCueAmpTick, Wave::Sine}};
constexpr CueNote kConfirm[] = {{1319, 90, kCueAmp, Wave::Sine}};
constexpr CueNote kRefused[] = {{330, 60, kCueAmp, Wave::Square}};
constexpr CueNote kChime[] = {{880, 90, kCueAmp, Wave::Sine}, {1319, 150, kCueAmp, Wave::Sine}};
constexpr CueNote kUrgent[] = {{880, 120, kCueAmpUrgent, Wave::Sine},
                               {1175, 120, kCueAmpUrgent, Wave::Sine},
                               {1568, 200, kCueAmpUrgent, Wave::Sine}};
constexpr CueNote kBeat[] = {{880, 80, kCueAmp, Wave::Sine}};
constexpr CueNote kGo[] = {{1319, 300, kCueAmp, Wave::Sine}};
constexpr CueNote kSuccess[] = {{523, 80, kCueAmp, Wave::Sine},
                                {659, 80, kCueAmp, Wave::Sine},
                                {784, 80, kCueAmp, Wave::Sine},
                                {1047, 160, kCueAmp, Wave::Sine}};
constexpr CueNote kDone[] = {
    {660, 120, kCueAmp, Wave::Sine}, {0, 80, 0.0f, Wave::Sine}, {660, 120, kCueAmp, Wave::Sine}};
constexpr CueNote kError[] = {
    {330, 200, kCueAmp, Wave::Square}, {0, 40, 0.0f, Wave::Sine}, {247, 320, kCueAmp, Wave::Square}};

}  // namespace cuetables

// The notes of a cue; count is set to how many.
inline const CueNote *cueNotes(Cue cue, size_t &count) {
  using namespace cuetables;
  switch (cue) {
    case Cue::Tick: count = sizeof(kTick) / sizeof(kTick[0]); return kTick;
    case Cue::Confirm: count = sizeof(kConfirm) / sizeof(kConfirm[0]); return kConfirm;
    case Cue::Refused: count = sizeof(kRefused) / sizeof(kRefused[0]); return kRefused;
    case Cue::Chime: count = sizeof(kChime) / sizeof(kChime[0]); return kChime;
    case Cue::Urgent: count = sizeof(kUrgent) / sizeof(kUrgent[0]); return kUrgent;
    case Cue::Beat: count = sizeof(kBeat) / sizeof(kBeat[0]); return kBeat;
    case Cue::Go: count = sizeof(kGo) / sizeof(kGo[0]); return kGo;
    case Cue::Success: count = sizeof(kSuccess) / sizeof(kSuccess[0]); return kSuccess;
    case Cue::SuccessShort: count = 3; return kSuccess;
    case Cue::Done: count = sizeof(kDone) / sizeof(kDone[0]); return kDone;
    case Cue::Error: count = sizeof(kError) / sizeof(kError[0]); return kError;
  }
  count = 0;
  return nullptr;
}

// Total length of a cue, rests included.
inline uint32_t cueDurationMs(Cue cue) {
  size_t count = 0;
  const CueNote *notes = cueNotes(cue, count);
  uint32_t total = 0;
  for (size_t i = 0; i < count; ++i) {
    total += notes[i].durMs;
  }
  return total;
}

// The longest cue the reader side plays whole through cueBlocking (it stalls
// the reader for that long; audio::kBlockingMaxMs). Every cue the reader hook
// uses (Tick, Confirm, Refused, Error: Error is 560 ms) must fit, or its end is
// cut without a release and clicks. A host test checks it.
constexpr uint32_t kBlockingCueMaxMs = 600;

}  // namespace lab::core
