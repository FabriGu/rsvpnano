#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

// Jumping from a card to its place in a book must never cost the reader a
// place, and neither may coming back. Three things are written down before a
// jump:
//
//   origin       the book and word the reader was on            (ks_o_path, ks_o_idx)
//   destination  the book the card opens, and the place that    (ks_d_path, ks_d_idx)
//                was saved for THAT book before the jump moved it
//   jump index   the word the jump opened the destination at    (ks_j_idx)
//
// "RETURN TO MY PLACE" undoes the jump: it puts the destination book's old
// place back first (when it is a different book), then reopens the origin.
//
// A return point does not expire, so it must not be trusted blindly: days
// later the reader may have read on in either book. One rule covers it. A
// book's old place is put back only while that book is still where the jump
// left it (within kReturnNearWords of the jump index). Otherwise the reader
// has read on there, and the newer place is the one to keep:
//
//   - the destination book read on: returning leaves it alone;
//   - the origin book read on (the reader went back by the Books menu):
//     returning opens it at its own newest place, not the stored word;
//   - a new jump made from anywhere but the last jump's landing spot starts a
//     fresh return point from where the reader is now.
namespace lab::keepsake {

// Same value as lab::kNoSavedPosition (checked where both are visible).
constexpr uint32_t kNoPosition = 0xFFFFFFFFu;

struct ReturnPoint {
  bool valid = false;
  char origPath[kMaxPathBytes] = {};
  uint32_t origIndex = 0;
  char destPath[kMaxPathBytes] = {};  // empty or equal to origPath: the jump stayed in one book
  uint32_t destIndex = kNoPosition;   // kNoPosition: that book had never been opened
  uint32_t jumpIndex = kNoPosition;   // kNoPosition: unknown, so nothing is ever put back
};

// The book the jump opened: destPath, or the origin's book when none is recorded.
const char *returnDestPath(const ReturnPoint &point);
bool returnIsSameBook(const ReturnPoint &point);
// The word that book goes back to: its place before the jump. In one book
// that is the origin word; a book never opened before goes to its first word.
uint32_t returnDestIndex(const ReturnPoint &point);

// `position` (a book's saved place now) is still where a jump to `jumpIndex`
// left it. False when either is unknown.
bool nearJumpTarget(uint32_t position, uint32_t jumpIndex);

struct ReturnStep {
  const char *path = nullptr;  // points into the ReturnPoint
  uint32_t index = 0;
  bool stayInLab = false;      // true: a silent restore, the deck stays open
};

struct ReturnPlan {
  size_t count = 0;
  ReturnStep steps[2];
};

// The opens that undo a jump, in order. `origNow` and `destNow` are the places
// saved for the two books right now (kNoPosition when unknown).
//
// One book: a single open at the stored word. Two books: the destination's old
// place first, but only if it is still near the jump index; then the origin,
// at its own saved place (which IS the stored word unless the reader has been
// back in that book since).
ReturnPlan planReturn(const ReturnPoint &point, uint32_t origNow, uint32_t destNow);

// One book, and the reader has read on from where the jump landed: going back
// would give up the newer place for the older one, so the deck asks first.
bool returnNeedsConfirm(const ReturnPoint &point, uint32_t destNow);

struct JumpInput {
  bool haveCurrent = false;        // an SD book is open (not the demo text)
  const char *currentPath = "";
  uint32_t currentIndex = 0;
  const char *destPath = "";       // the keep's book
  uint32_t jumpIndex = 0;          // the keep's word
  uint32_t destSaved = kNoPosition;     // place saved for destPath now (the live word if it is open)
  uint32_t oldDestSaved = kNoPosition;  // same for the existing point's destination book
};

struct JumpPlan {
  bool pointChanged = false;           // store `updated`
  bool restoreOldDestination = false;  // first reopen the old destination at its old place
};

// What to write down before jumping, given the return point already stored
// (if any). `updated` receives the point to store.
//
// The reader is "away" when the open book is the old point's destination and
// still near its jump index: a second jump made while peeking. Then the first
// origin stands. From anywhere else the old point is spent and the origin is
// where the reader is now. Either way the old destination gets its old place
// back first if it is still near its jump index, unless the new jump goes into
// that same book, in which case the old place simply stays on record.
// With no SD book open there is no place to lose and nothing changes.
JumpPlan planJump(const ReturnPoint &existing, const JumpInput &in, ReturnPoint &updated);

}  // namespace lab::keepsake
