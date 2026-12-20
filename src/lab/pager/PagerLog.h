#pragma once

#include <Arduino.h>

#include "lab/pager/core/MessageQueue.h"

// The Pager's files on the SD card. Everything here works with no card: the
// history is then just not saved, and the idle screen says so.
namespace lab::pager::log {

constexpr const char *kLogDir = "/inbox";
constexpr const char *kLogPath = "/inbox/pager.log";
constexpr const char *kOldLogPath = "/inbox/pager.old";
constexpr const char *kConfPath = "/config/pager.conf";

enum class Status : uint8_t {
  Ok,
  NoCard,       // no SD card mounted: nothing is saved
  WriteFailed,  // the card is there but the last write did not work
};

// Start of a session. storageReady is lab::Host::storageReady().
void begin(bool storageReady);
Status status();
const char *statusText();  // "ok" / "no card" / "write failed"

// Appends one message (open, append, close), rotating pager.log to pager.old
// first when it has reached kLogRotateBytes. False when it was not saved.
bool append(const Message &message);

// Reads the last kLogTailBytes of the log into the queue (newest last), as
// read messages. Returns how many lines were restored.
size_t loadTail(MessageQueue &queue);

// Deletes pager.log and pager.old ("CLEAR ALL"). False when a file is left.
bool clear();

enum class KeyResult : uint8_t {
  NoKey,     // no card, no file, or no key= line: requests are not checked
  Key,       // `key` holds the shared key
  BadFile,   // the file exists but cannot be read, or its key= line is unusable
};

// Reads key=... from /config/pager.conf.
KeyResult loadAccessKey(char *key, size_t cap);

}  // namespace lab::pager::log
