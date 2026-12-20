#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/lightbrush/core/LightBrushTuning.h"

// The setup choices and the rules that override them. Values are stored in
// preferences as numbers, so the order of each enum is fixed.
namespace lab::lightbrush {

enum class Source : uint8_t { Text = 0, BookLine, Rainbow, Comet, TestCard, Count };
enum class Pace : uint8_t { Gyro = 0, Timed3, Timed6, Count };

// Why the pace on screen is not the one that was chosen.
enum class PaceReason : uint8_t { None, LongText, BookLine, NoGyro };

struct PacePlan {
  Pace pace = Pace::Gyro;
  PaceReason reason = PaceReason::None;
};

// Long text and book lines have too many columns for the display to keep up
// with a hand sweep (kMaxColumnsPerSec), so they are always TIMED 6 S. Without
// a working gyro nothing can be gyro-paced.
inline PacePlan planPace(Pace chosen, Source source, size_t textLength, bool gyroAvailable) {
  if (source == Source::BookLine) {
    return PacePlan{Pace::Timed6, PaceReason::BookLine};
  }
  if (source == Source::Text && textLength > static_cast<size_t>(kMaxGyroChars)) {
    return PacePlan{Pace::Timed6, PaceReason::LongText};
  }
  if (chosen == Pace::Gyro && !gyroAvailable) {
    return PacePlan{Pace::Timed3, PaceReason::NoGyro};
  }
  return PacePlan{chosen < Pace::Count ? chosen : Pace::Gyro, PaceReason::None};
}

constexpr bool isTimed(Pace pace) { return pace != Pace::Gyro; }

constexpr uint32_t timedDurationMs(Pace pace) { return pace == Pace::Timed6 ? kTimedLongMs : kTimedShortMs; }

// The next pace a tap selects. Without a gyro the choice is between the two
// timed paces only.
inline Pace nextPace(Pace chosen, bool gyroAvailable) {
  Pace next = static_cast<Pace>((static_cast<uint8_t>(chosen) + 1) % static_cast<uint8_t>(Pace::Count));
  if (next == Pace::Gyro && !gyroAvailable) {
    next = Pace::Timed3;
  }
  return next;
}

}  // namespace lab::lightbrush
