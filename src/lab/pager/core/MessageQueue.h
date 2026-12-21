#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

enum class Priority : uint8_t {
  Quiet = 0,   // no sound, no card: history only
  Normal = 1,  // chime, card
  Urgent = 2,  // three rising notes, inverted pulsing card, re-beeps
};

const char *priorityName(Priority priority);
// "quiet" / "normal" / "urgent" (any case). False for anything else.
bool parsePriority(const char *text, Priority &priority);

struct Message {
  uint16_t id = 0;  // 0 = empty slot
  Priority priority = Priority::Normal;
  bool unread = false;       // not yet noticed (tap, pick-up, history opened)
  bool pending = false;      // still waiting for its turn as a card
  bool alerted = false;      // its arrival sound has played
  bool logged = false;       // written to the SD log (or came from it)
  bool thisSession = false;  // receivedMs is meaningful
  uint32_t receivedMs = 0;   // millis() at arrival
  uint32_t epoch = 0;        // UTC seconds at arrival, 0 when the clock was not set
  char title[kMaxTitleChars + 1] = {};
  char text[kMaxMessageChars + 1] = {};
};

// The last kHistorySize messages, oldest overwritten first, plus which of them
// still wait to be shown. Cards are handed out urgent first, then oldest first.
class MessageQueue {
 public:
  // A new arrival. Unread; pending unless Quiet. Returns its id (never 0).
  uint16_t push(Priority priority, const char *title, const char *text, uint32_t nowMs,
                uint32_t epoch);
  // An entry read back from the log: already read, never pending.
  void restore(Priority priority, const char *title, const char *text, uint32_t epoch);

  size_t count() const { return count_; }
  // 0 = newest. nullptr when out of range.
  const Message *newest(size_t index) const;
  Message *newest(size_t index);
  Message *find(uint16_t id);
  const Message *find(uint16_t id) const;

  size_t unreadCount() const;
  size_t pendingCount() const;
  size_t pendingCount(Priority priority) const;
  // The next card: the oldest pending Urgent, else (unless urgentOnly) the
  // oldest pending Normal. nullptr when nothing waits.
  Message *nextPending(bool urgentOnly = false);
  // The oldest message not yet written to the log; nullptr when all are.
  Message *nextUnlogged();

  void markAllRead();  // also clears pending
  void clear();

 private:
  Message &slotForPush();
  size_t slotIndex(size_t age) const;  // age 0 = oldest

  Message slots_[kHistorySize];
  size_t head_ = 0;   // where the next push goes
  size_t count_ = 0;
  uint16_t nextId_ = 1;
};

// Seconds since the message arrived. False when it cannot be known: an entry
// from an earlier session needs both its own epoch and the current one.
bool messageAgeSeconds(const Message &message, uint32_t nowMs, uint32_t nowEpoch,
                       uint32_t &seconds);
// "NOW", "2M AGO" (lab::core::formatAge), or "" when the age cannot be known.
// Returns the length written.
size_t formatMessageAge(const Message &message, uint32_t nowMs, uint32_t nowEpoch, char *out,
                        size_t cap);

// --- Log lines: epoch<TAB>priority<TAB>title<TAB>text ------------------------

struct LogRecord {
  uint32_t epoch = 0;
  Priority priority = Priority::Normal;
  char title[kMaxTitleChars + 1] = {};
  char text[kMaxMessageChars + 1] = {};
};

// Writes one line including the trailing '\n'. Returns its length, or 0 when
// `cap` is too small (nothing useful is written then).
size_t formatLogLine(const Message &message, char *out, size_t cap);
// Parses one line (with or without its line ending). False for anything that
// is not a complete record with a non-empty text.
bool parseLogLine(const char *line, LogRecord &record);

}  // namespace lab::pager
