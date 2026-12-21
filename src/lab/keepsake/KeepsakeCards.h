#pragma once

#include <Preferences.h>

#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/ReturnPoint.h"

namespace lab::keepsake {

enum class CardKind : uint8_t { None, Return, Keep, Imported };

// Which card the deck shows: the Return card first while a return point
// exists, then KeepsakeStore's cards (keeps newest first, then imported
// quotes). Holds the card on screen in PSRAM buffers.
class KeepsakeCards {
 public:
  bool allocate();  // false: out of memory (said on Serial)
  bool ready() const { return buffers_ != nullptr; }

  // Rereads the return point and the card at the current index (index 0 when
  // it is past the end).
  void reload(Preferences &prefs);
  // Next (+1) or previous (-1), wrapping.
  void step(int direction, Preferences &prefs);
  void setIndex(size_t index) { index_ = index; }

  size_t index() const { return index_; }
  size_t count() const;
  size_t storeIndex() const { return index_ - (hasReturn_ ? 1 : 0); }
  CardKind kind() const;
  bool hasReturn() const { return hasReturn_; }

  bool recordOk() const { return recordOk_; }
  const KeepRecord &record() const { return buffers_->record; }
  const char *text() const { return buffers_->cardText; }  // cut to kCardMaxWords
  ReturnPoint &point() { return buffers_->point; }
  // Where a jump builds its new point, so point() still holds the old one.
  ReturnPoint &nextPoint() { return buffers_->nextPoint; }

 private:
  struct Buffers {
    KeepRecord record;
    char cardText[kMaxTextBytes];
    ReturnPoint point;  // as stored in preferences
    ReturnPoint nextPoint;
  };

  Buffers *buffers_ = nullptr;
  size_t index_ = 0;
  bool hasReturn_ = false;
  bool recordOk_ = false;
};

}  // namespace lab::keepsake
