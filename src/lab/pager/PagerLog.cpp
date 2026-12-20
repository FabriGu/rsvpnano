#include "lab/pager/PagerLog.h"

#include <FS.h>

#include <cstring>

#include "board/BoardStorage.h"
#include "lab/pager/core/AccessKey.h"
#include "lab/pager/core/PagerTuning.h"
#include "storage/fs/StorageFiles.h"

namespace lab::pager::log {

namespace {

constexpr size_t kConfLineMax = 128;
constexpr size_t kConfMaxBytes = 4096;  // a config file, not a novel

Status gStatus = Status::NoCard;
bool gStorageReady = false;
bool gDirectoryChecked = false;

void fail(const char *what) {
  if (gStatus != Status::WriteFailed) {
    Serial.printf("[pager-log] %s; messages are not being saved\n", what);
  }
  gStatus = Status::WriteFailed;
}

// Moves a full log aside. A failure here is not fatal: appending continues
// into the oversized file rather than losing messages.
void rotateIfNeeded(fs::FS &fs) {
  File current = fs.open(kLogPath, FILE_READ);
  if (!current) {
    return;  // no log yet
  }
  const size_t size = current.size();
  current.close();
  if (size < kLogRotateBytes) {
    return;
  }
  if (fs.exists(kOldLogPath) && !fs.remove(kOldLogPath)) {
    Serial.printf("[pager-log] could not remove %s; log keeps growing\n", kOldLogPath);
    return;
  }
  if (!fs.rename(kLogPath, kOldLogPath)) {
    Serial.printf("[pager-log] could not rotate %s; log keeps growing\n", kLogPath);
    return;
  }
  Serial.printf("[pager-log] rotated %u bytes to %s\n", static_cast<unsigned>(size), kOldLogPath);
}

}  // namespace

void begin(bool storageReady) {
  gStorageReady = storageReady;
  gDirectoryChecked = false;
  gStatus = storageReady ? Status::Ok : Status::NoCard;
  if (!storageReady) {
    Serial.println("[pager-log] no SD card: history will not be saved");
  }
}

Status status() { return gStatus; }

const char *statusText() {
  switch (gStatus) {
    case Status::Ok:
      return "ok";
    case Status::WriteFailed:
      return "write failed";
    case Status::NoCard:
    default:
      return "no card";
  }
}

bool append(const Message &message) {
  if (!gStorageReady) {
    return false;
  }
  char line[kLogLineMax];
  const size_t length = formatLogLine(message, line, sizeof(line));
  if (length == 0) {
    fail("log line did not fit its buffer");
    return false;
  }

  fs::FS &fs = Board::Storage::filesystem();
  if (!gDirectoryChecked) {
    if (!StorageFiles::ensureDirectory(kLogDir, "pager-log")) {
      fail("could not create /inbox");
      return false;
    }
    gDirectoryChecked = true;
  }
  rotateIfNeeded(fs);

  File file = fs.open(kLogPath, FILE_APPEND);
  if (!file) {
    fail("could not open /inbox/pager.log");
    return false;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t *>(line), length);
  file.close();
  if (written != length) {
    fail("short write to /inbox/pager.log");
    return false;
  }
  gStatus = Status::Ok;  // a later success clears an earlier failure
  return true;
}

size_t loadTail(MessageQueue &queue) {
  if (!gStorageReady) {
    return 0;
  }
  fs::FS &fs = Board::Storage::filesystem();
  File file = fs.open(kLogPath, FILE_READ);
  if (!file) {
    return 0;  // first run: no log yet
  }
  const size_t size = file.size();
  bool skipPartialLine = false;
  if (size > kLogTailBytes) {
    if (!file.seek(size - kLogTailBytes)) {
      Serial.println("[pager-log] could not seek in pager.log; history not loaded");
      file.close();
      return 0;
    }
    skipPartialLine = true;  // the tail starts in the middle of a line
  }

  // Line by line with one line-sized buffer: nothing here scales with the file.
  char line[kLogLineMax];
  size_t length = 0;
  bool overflow = false;
  size_t restored = 0;
  size_t rejected = 0;
  size_t remaining = size > kLogTailBytes ? kLogTailBytes : size;
  LogRecord record;
  while (remaining > 0) {
    const int value = file.read();
    if (value < 0) {
      break;
    }
    --remaining;
    const char c = static_cast<char>(value);
    if (c != '\n') {
      if (length + 1 < sizeof(line)) {
        line[length++] = c;
      } else {
        overflow = true;
      }
      continue;
    }
    line[length] = '\0';
    if (skipPartialLine) {
      skipPartialLine = false;
    } else if (!overflow && parseLogLine(line, record)) {
      queue.restore(record.priority, record.title, record.text, record.epoch);
      ++restored;
    } else if (length > 0) {
      ++rejected;
    }
    length = 0;
    overflow = false;
  }
  // A last line without '\n' is a write that was cut off: ignored.
  file.close();
  if (rejected > 0) {
    Serial.printf("[pager-log] skipped %u damaged line(s) in pager.log\n",
                  static_cast<unsigned>(rejected));
  }
  Serial.printf("[pager-log] restored %u message(s) from the last %u bytes\n",
                static_cast<unsigned>(restored),
                static_cast<unsigned>(size > kLogTailBytes ? kLogTailBytes : size));
  return restored;
}

bool clear() {
  if (!gStorageReady) {
    return true;  // nothing was saved
  }
  fs::FS &fs = Board::Storage::filesystem();
  bool ok = true;
  for (const char *path : {kLogPath, kOldLogPath}) {
    if (fs.exists(path) && !fs.remove(path)) {
      Serial.printf("[pager-log] could not delete %s\n", path);
      ok = false;
    }
  }
  if (!ok) {
    gStatus = Status::WriteFailed;
  }
  return ok;
}

KeyResult loadAccessKey(char *key, size_t cap) {
  if (key != nullptr && cap > 0) {
    key[0] = '\0';
  }
  if (!gStorageReady || key == nullptr || cap == 0) {
    return KeyResult::NoKey;
  }
  fs::FS &fs = Board::Storage::filesystem();
  if (!fs.exists(kConfPath)) {
    return KeyResult::NoKey;
  }
  File file = fs.open(kConfPath, FILE_READ);
  if (!file || file.isDirectory()) {
    // The file is there, so a key was probably intended: do not run open.
    Serial.printf("[pager] %s exists but cannot be read\n", kConfPath);
    if (file) {
      file.close();
    }
    return KeyResult::BadFile;
  }

  char line[kConfLineMax];
  size_t length = 0;
  bool overflow = false;
  KeyResult result = KeyResult::NoKey;
  size_t budget = kConfMaxBytes;
  bool more = true;
  while (more && result == KeyResult::NoKey) {
    const int value = budget > 0 ? file.read() : -1;
    if (budget > 0) {
      --budget;
    }
    more = value >= 0;
    const char c = more ? static_cast<char>(value) : '\n';
    if (c != '\n') {
      if (length + 1 < sizeof(line)) {
        line[length++] = c;
      } else {
        overflow = true;
      }
      continue;
    }
    line[length] = '\0';
    // An over-long line cannot be judged; if it is the key line, fail closed.
    if (overflow) {
      char probe[8];
      if (parseConfLine(line, probe, sizeof(probe)) != ConfLine::Ignored) {
        result = KeyResult::BadFile;
      }
    } else {
      switch (parseConfLine(line, key, cap)) {
        case ConfLine::Key:
          result = KeyResult::Key;
          break;
        case ConfLine::BadKey:
          result = KeyResult::BadFile;
          break;
        case ConfLine::Ignored:
        default:
          break;
      }
    }
    length = 0;
    overflow = false;
  }
  file.close();
  if (result == KeyResult::BadFile) {
    key[0] = '\0';
    Serial.printf("[pager] %s: the key= line is not usable (A-Z a-z 0-9 . _ - only, 1-%u chars)\n",
                  kConfPath, static_cast<unsigned>(kMaxKeyChars));
  } else if (result == KeyResult::Key) {
    Serial.printf("[pager] access key loaded from %s (%u chars)\n", kConfPath,
                  static_cast<unsigned>(std::strlen(key)));
  }
  return result;
}

}  // namespace lab::pager::log
