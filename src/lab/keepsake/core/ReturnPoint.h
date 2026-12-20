#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

// Jumping from a card to its place in a book must never cost the reader their
// own place. Two things are at risk and both are written down before a jump:
//
//   origin       the book and word the reader was on            (ks_o_path, ks_o_idx)
//   destination  the book the card opens, and the place that    (ks_d_path, ks_d_idx)
//                was saved for THAT book before the jump moved it
//
// "RETURN TO MY PLACE" undoes the jump: it puts the destination book's old
// place back first (when it is a different book), then reopens the origin.
namespace lab::keepsake {

// Same value as lab::kNoSavedPosition (checked where both are visible).
constexpr uint32_t kNoPosition = 0xFFFFFFFFu;

struct ReturnPoint {
  bool valid = false;
  char origPath[kMaxPathBytes] = {};
  uint32_t origIndex = 0;
  char destPath[kMaxPathBytes] = {};
  uint32_t destIndex = kNoPosition;  // kNoPosition: that book had never been opened
};

struct ReturnStep {
  const char *path = nullptr;  // points into the ReturnPoint
  uint32_t index = 0;
  bool stayInLab = false;      // true: a silent restore, the deck stays open
};

struct ReturnPlan {
  size_t count = 0;
  ReturnStep steps[2];
};

// The opens that undo a jump, in order. Origin and destination the same book:
// one open. Different books: the destination's old place first, then the origin.
ReturnPlan planReturn(const ReturnPoint &point);

struct JumpPlan {
  bool storeOrigin = false;       // write ks_o_* from the current position
  bool storeDestination = false;  // write ks_d_* for the book about to open
  bool restoreOldDestination = false;  // put the previous jump's book back first
};

// What to write down before jumping to `newDestPath`.
//
// No return point yet: origin and destination are stored (nothing is stored
// when no SD book is open, because there is no place to lose). A return point
// already exists (a second jump before returning): the first origin is kept;
// a jump into the origin's or the previous destination's book needs nothing
// new; a jump into a third book first restores the previous destination's old
// place, then records the new destination.
JumpPlan planJump(const ReturnPoint &existing, bool haveCurrentBook, const char *newDestPath);

}  // namespace lab::keepsake
