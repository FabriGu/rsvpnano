#pragma once

#include <Arduino.h>

#include "lab/core/NoteSequencer.h"
#include "lab/hal/LabSound.h"
#include "lab/pager/core/Presenter.h"

// The Pager's sounds, as notes for lab::sound. Tune by ear on the device: the
// little speaker is weak below about 300 Hz, so the "low" notes are squares.
namespace lab::pager {

struct CueNote {
  uint16_t freqHz;  // 0 = rest
  uint16_t durMs;
  float amp;
  core::Wave wave;
};

constexpr CueNote kChimeNotes[] = {
    {880, 90, 0.5f, core::Wave::Sine},
    {1319, 150, 0.5f, core::Wave::Sine},
};
// Three rising notes.
constexpr CueNote kUrgentNotes[] = {
    {880, 120, 0.8f, core::Wave::Sine},
    {1175, 120, 0.8f, core::Wave::Sine},
    {1568, 200, 0.8f, core::Wave::Sine},
};
constexpr CueNote kSoftNotes[] = {
    {660, 120, 0.25f, core::Wave::Sine},
};
// Rising arpeggio.
constexpr CueNote kMeterDoneNotes[] = {
    {523, 90, 0.5f, core::Wave::Sine},
    {659, 90, 0.5f, core::Wave::Sine},
    {784, 90, 0.5f, core::Wave::Sine},
    {1047, 180, 0.5f, core::Wave::Sine},
};
// Two low notes.
constexpr CueNote kMeterFailedNotes[] = {
    {330, 200, 0.6f, core::Wave::Square},
    {0, 40, 0.0f, core::Wave::Sine},
    {247, 320, 0.6f, core::Wave::Square},
};
constexpr CueNote kAskPromptNotes[] = {
    {988, 80, 0.5f, core::Wave::Sine},
    {0, 60, 0.0f, core::Wave::Sine},
    {988, 80, 0.5f, core::Wave::Sine},
};
constexpr CueNote kAskAnsweredNotes[] = {
    {1319, 90, 0.5f, core::Wave::Sine},
};

// Queues the notes of one cue. A full note queue drops the rest, which is the
// right outcome in a flood.
inline void playCue(Cue cue) {
  const CueNote *notes = nullptr;
  size_t count = 0;
  switch (cue) {
    case Cue::Chime:
      notes = kChimeNotes;
      count = sizeof(kChimeNotes) / sizeof(kChimeNotes[0]);
      break;
    case Cue::Urgent:
      notes = kUrgentNotes;
      count = sizeof(kUrgentNotes) / sizeof(kUrgentNotes[0]);
      break;
    case Cue::Soft:
      notes = kSoftNotes;
      count = sizeof(kSoftNotes) / sizeof(kSoftNotes[0]);
      break;
    case Cue::MeterDone:
      notes = kMeterDoneNotes;
      count = sizeof(kMeterDoneNotes) / sizeof(kMeterDoneNotes[0]);
      break;
    case Cue::MeterFailed:
      notes = kMeterFailedNotes;
      count = sizeof(kMeterFailedNotes) / sizeof(kMeterFailedNotes[0]);
      break;
    case Cue::AskPrompt:
      notes = kAskPromptNotes;
      count = sizeof(kAskPromptNotes) / sizeof(kAskPromptNotes[0]);
      break;
    case Cue::AskAnswered:
      notes = kAskAnsweredNotes;
      count = sizeof(kAskAnsweredNotes) / sizeof(kAskAnsweredNotes[0]);
      break;
    case Cue::None:
    default:
      return;
  }
  for (size_t i = 0; i < count; ++i) {
    if (notes[i].freqHz == 0) {
      sound::rest(notes[i].durMs);
    } else {
      sound::note(notes[i].freqHz, notes[i].durMs, notes[i].amp, notes[i].wave);
    }
  }
}

}  // namespace lab::pager
