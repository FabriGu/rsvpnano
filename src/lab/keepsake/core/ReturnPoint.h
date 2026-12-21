#pragma once

#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

// Tapping a card jumps into its book; the Return card undoes that. One blob in
// preferences (ks_ret, ReturnPointPrefs) holds where the reader was, which book
// the jump opened, that book's saved place before the jump, and the word the
// jump opened it at. A new jump overwrites it.
namespace lab::keepsake {

constexpr uint32_t kNoPosition = 0xFFFFFFFFu;  // = lab::kNoSavedPosition
constexpr uint8_t kReturnPointVersion = 1;

struct ReturnPoint {
  uint8_t version = 0;  // kReturnPointVersion when stored
  char origPath[kMaxPathBytes] = {};
  uint32_t origIndex = 0;
  uint8_t origPercent = 0;
  char destPath[kMaxPathBytes] = {};
  uint32_t destSaved = kNoPosition;  // dest's saved place before the jump
  uint32_t jumpIndex = kNoPosition;
};

bool returnPointValid(const ReturnPoint &point);

// `position` (a book's saved place now) is within kReturnNearWords of where a
// jump to `jumpIndex` left it. False when either is unknown.
bool nearJumpTarget(uint32_t position, uint32_t jumpIndex);

// The destination goes back to destSaved before the origin reopens only when it
// is another book AND still near the jump target (`destNow` is its saved place
// now): read on further and the newer place is the one to keep.
bool returnRestoresDest(const ReturnPoint &point, uint32_t destNow);
uint32_t returnDestIndex(const ReturnPoint &point);  // destSaved, or 0 when never opened

}  // namespace lab::keepsake
