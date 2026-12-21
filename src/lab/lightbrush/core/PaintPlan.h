#pragma once

#include <algorithm>
#include <cstdint>

#include "lab/core/Cues.h"
#include "lab/lightbrush/core/LightBrushTuning.h"
#include "lab/lightbrush/core/SweepTracker.h"

// The setup choices and the rules that turn them into a take: pace, swing,
// column order, backlight and the verdict after a pass. Values are stored in
// preferences as numbers, so the order of each enum is fixed. The device has
// never run, so there is no migration: an out-of-range value loads as the
// default.
namespace lab::lightbrush {

enum class Source : uint8_t { Text = 0, Rainbow, Comet, TestCard, Count };
enum class Pace : uint8_t { Gyro = 0, Timed, Count };

// Why the pace used is not the one that was chosen.
enum class PaceReason : uint8_t { None, NoGyro };

struct PacePlan {
  Pace pace = Pace::Gyro;
  PaceReason reason = PaceReason::None;
};

// Every text length is gyro-paced; only a missing gyro forces Timed.
inline PacePlan planPace(Pace chosen, bool gyroAvailable) {
  if (chosen != Pace::Timed && !gyroAvailable) {
    return PacePlan{Pace::Timed, PaceReason::NoGyro};
  }
  return PacePlan{chosen == Pace::Timed ? Pace::Timed : Pace::Gyro, PaceReason::None};
}

// The swing a gyro pass covers: a fixed angle per column, so letters keep
// their shape whatever the text length. Clamped to what the arc map handles.
constexpr float sweepDegFor(int columns, bool wide) {
  return std::clamp(static_cast<float>(columns) * (wide ? kWidePitchDeg : kColumnPitchDeg), kSweepDegMin,
                    kSweepDegMax);
}

// Whether strip column 0 must be painted last so the photo reads left to
// right. direction is the pass's yaw sign (0 in timed pace, where the hand is
// told to go camera-left to camera-right); Mirror swaps the result.
constexpr bool columnsReversed(int direction, bool mirrorSetting) {
  return (direction != 0 && direction != kCameraYawSign) != mirrorSetting;
}

// What a take amounted to.
enum class Verdict : uint8_t { Good, TooFast, Wider, Timed, NoSweep };

inline Verdict verdictFor(SweepState state, const SweepStats &stats) {
  if (state != SweepState::Completed && state != SweepState::Stalled) {
    return Verdict::NoSweep;
  }
  if (stats.timed) {
    return Verdict::Timed;
  }
  switch (sweepHint(stats)) {
    case SweepHint::Slower: return Verdict::TooFast;
    case SweepHint::Wider: return Verdict::Wider;
    case SweepHint::None:
    default: return Verdict::Good;
  }
}

// The one cue that ends a take: the screen faces the camera, so the outcome
// has to be heard.
constexpr core::Cue cueFor(Verdict verdict) {
  switch (verdict) {
    case Verdict::Good:
    case Verdict::Timed: return core::Cue::SuccessShort;
    case Verdict::TooFast:
    case Verdict::Wider: return core::Cue::Done;
    case Verdict::NoSweep:
    default: return core::Cue::Error;
  }
}

// Backlight while armed: full when light is on the slit or about to be (the
// countdown flashes, painting, a sweep that is starting), else dark so the
// glow of the LCD's black does not fog the photo.
constexpr uint8_t backlightFor(bool countdown, bool painting, bool startCandidate) {
  return countdown || painting || startCandidate ? 100 : kDarkBacklightPercent;
}

}  // namespace lab::lightbrush
