#include "lab/pager/core/MessageQueue.h"

#include <strings.h>

#include <cstdio>
#include <cstring>

#include "lab/core/LabFormat.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

namespace {

// Matches lab::core::kClockMinValidEpoch (2026-01-01): anything earlier is a
// clock that was never set.
constexpr uint32_t kMinValidEpoch = 1767225600u;

}  // namespace

const char *priorityName(Priority priority) {
  switch (priority) {
    case Priority::Quiet:
      return "quiet";
    case Priority::Urgent:
      return "urgent";
    case Priority::Normal:
    default:
      return "normal";
  }
}

bool parsePriority(const char *text, Priority &priority) {
  if (text == nullptr) {
    return false;
  }
  if (strcasecmp(text, "quiet") == 0) {
    priority = Priority::Quiet;
    return true;
  }
  if (strcasecmp(text, "normal") == 0) {
    priority = Priority::Normal;
    return true;
  }
  if (strcasecmp(text, "urgent") == 0) {
    priority = Priority::Urgent;
    return true;
  }
  return false;
}

size_t MessageQueue::slotIndex(size_t age) const {
  return (head_ + kHistorySize - count_ + age) % kHistorySize;
}

Message &MessageQueue::slotForPush() {
  Message &slot = slots_[head_];
  head_ = (head_ + 1) % kHistorySize;
  if (count_ < kHistorySize) {
    ++count_;
  }
  slot = Message{};
  slot.id = nextId_;
  nextId_ = static_cast<uint16_t>(nextId_ + 1);
  if (nextId_ == 0) {
    nextId_ = 1;
  }
  return slot;
}

uint16_t MessageQueue::push(Priority priority, const char *title, const char *text, uint32_t nowMs,
                            uint32_t epoch) {
  Message &slot = slotForPush();
  slot.priority = priority;
  slot.unread = true;
  slot.pending = priority != Priority::Quiet;
  slot.thisSession = true;
  slot.receivedMs = nowMs;
  slot.epoch = epoch;
  copyText(slot.title, sizeof(slot.title), title);
  copyText(slot.text, sizeof(slot.text), text);
  return slot.id;
}

void MessageQueue::restore(Priority priority, const char *title, const char *text, uint32_t epoch) {
  Message &slot = slotForPush();
  slot.priority = priority;
  slot.logged = true;
  slot.alerted = true;
  slot.epoch = epoch;
  copyText(slot.title, sizeof(slot.title), title);
  copyText(slot.text, sizeof(slot.text), text);
}

const Message *MessageQueue::newest(size_t index) const {
  if (index >= count_) {
    return nullptr;
  }
  return &slots_[slotIndex(count_ - 1 - index)];
}

Message *MessageQueue::newest(size_t index) {
  return const_cast<Message *>(static_cast<const MessageQueue *>(this)->newest(index));
}

const Message *MessageQueue::find(uint16_t id) const {
  if (id == 0) {
    return nullptr;
  }
  for (size_t age = 0; age < count_; ++age) {
    const Message &slot = slots_[slotIndex(age)];
    if (slot.id == id) {
      return &slot;
    }
  }
  return nullptr;
}

Message *MessageQueue::find(uint16_t id) {
  return const_cast<Message *>(static_cast<const MessageQueue *>(this)->find(id));
}

size_t MessageQueue::unreadCount() const {
  size_t total = 0;
  for (size_t age = 0; age < count_; ++age) {
    total += slots_[slotIndex(age)].unread ? 1 : 0;
  }
  return total;
}

size_t MessageQueue::pendingCount() const {
  size_t total = 0;
  for (size_t age = 0; age < count_; ++age) {
    total += slots_[slotIndex(age)].pending ? 1 : 0;
  }
  return total;
}

size_t MessageQueue::pendingCount(Priority priority) const {
  size_t total = 0;
  for (size_t age = 0; age < count_; ++age) {
    const Message &slot = slots_[slotIndex(age)];
    total += (slot.pending && slot.priority == priority) ? 1 : 0;
  }
  return total;
}

Message *MessageQueue::nextPending(bool urgentOnly) {
  Message *firstNormal = nullptr;
  for (size_t age = 0; age < count_; ++age) {
    Message &slot = slots_[slotIndex(age)];
    if (!slot.pending) {
      continue;
    }
    if (slot.priority == Priority::Urgent) {
      return &slot;
    }
    if (firstNormal == nullptr) {
      firstNormal = &slot;
    }
  }
  return urgentOnly ? nullptr : firstNormal;
}

Message *MessageQueue::nextUnlogged() {
  for (size_t age = 0; age < count_; ++age) {
    Message &slot = slots_[slotIndex(age)];
    if (!slot.logged) {
      return &slot;
    }
  }
  return nullptr;
}

void MessageQueue::markAllRead() {
  for (size_t age = 0; age < count_; ++age) {
    Message &slot = slots_[slotIndex(age)];
    slot.unread = false;
    slot.pending = false;
  }
}

void MessageQueue::clear() {
  for (Message &slot : slots_) {
    slot = Message{};
  }
  head_ = 0;
  count_ = 0;
  // nextId_ keeps counting so an old id can never name a new message.
}

bool messageAgeSeconds(const Message &message, uint32_t nowMs, uint32_t nowEpoch,
                       uint32_t &seconds) {
  if (message.thisSession) {
    seconds = elapsedMs(nowMs, message.receivedMs) / 1000u;
    return true;
  }
  if (message.epoch >= kMinValidEpoch && nowEpoch >= kMinValidEpoch && nowEpoch >= message.epoch) {
    seconds = nowEpoch - message.epoch;
    return true;
  }
  return false;
}

size_t formatMessageAge(const Message &message, uint32_t nowMs, uint32_t nowEpoch, char *out,
                        size_t cap) {
  if (out == nullptr || cap == 0) {
    return 0;
  }
  out[0] = '\0';
  uint32_t seconds = 0;
  if (!messageAgeSeconds(message, nowMs, nowEpoch, seconds)) {
    return 0;  // no age rather than a wrong one
  }
  return core::formatAge(seconds, out, cap);
}

size_t formatLogLine(const Message &message, char *out, size_t cap) {
  if (out == nullptr || cap == 0) {
    return 0;
  }
  const int written = std::snprintf(out, cap, "%lu\t%s\t%s\t%s\n",
                                    static_cast<unsigned long>(message.epoch),
                                    priorityName(message.priority), message.title, message.text);
  if (written <= 0 || static_cast<size_t>(written) >= cap) {
    out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written);
}

bool parseLogLine(const char *line, LogRecord &record) {
  record = LogRecord{};
  if (line == nullptr) {
    return false;
  }

  // Field 1: epoch, digits only.
  const char *cursor = line;
  uint32_t epoch = 0;
  size_t digits = 0;
  for (; *cursor >= '0' && *cursor <= '9'; ++cursor, ++digits) {
    if (digits >= 10 || epoch > (0xFFFFFFFFu - static_cast<uint32_t>(*cursor - '0')) / 10u) {
      return false;
    }
    epoch = epoch * 10u + static_cast<uint32_t>(*cursor - '0');
  }
  if (digits == 0 || *cursor != '\t') {
    return false;
  }
  ++cursor;

  // Field 2: priority.
  char priorityText[8] = {};
  size_t priorityLength = 0;
  for (; *cursor != '\0' && *cursor != '\t'; ++cursor) {
    if (priorityLength + 1 >= sizeof(priorityText)) {
      return false;
    }
    priorityText[priorityLength++] = *cursor;
  }
  if (*cursor != '\t' || !parsePriority(priorityText, record.priority)) {
    return false;
  }
  ++cursor;

  // Field 3: title (may be empty); longer than the buffer is clamped.
  size_t titleLength = 0;
  for (; *cursor != '\0' && *cursor != '\t'; ++cursor) {
    if (*cursor == '\n' || *cursor == '\r') {
      return false;
    }
    if (titleLength < kMaxTitleChars) {
      record.title[titleLength++] = *cursor;
    }
  }
  if (*cursor != '\t') {
    return false;
  }
  ++cursor;

  // Field 4: text up to the line ending.
  size_t textLength = 0;
  for (; *cursor != '\0' && *cursor != '\n' && *cursor != '\r'; ++cursor) {
    if (textLength < kMaxMessageChars) {
      record.text[textLength++] = *cursor == '\t' ? ' ' : *cursor;
    }
  }
  record.epoch = epoch;
  return textLength > 0;
}

}  // namespace lab::pager
