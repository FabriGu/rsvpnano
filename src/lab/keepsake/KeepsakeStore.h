#pragma once

#include <Arduino.h>
#include <FS.h>

#include <vector>

#include "lab/keepsake/core/KeepsakeFormat.h"

namespace lab::keepsake {

enum class StoreStatus : uint8_t {
  Ok,
  NoCard,   // SD card not mounted
  IoError,  // the card refused something; details are on Serial
};

// The SD side of Keepsakes. Every operation opens what it needs, does its work
// and closes it again: no file handle outlives a call, because the card is
// unmounted for USB transfer, sleep and power off.
//
// index.tsv is the source of truth. The per-book Markdown files are an export
// and are rebuilt from it after a delete.
class KeepsakeStore {
 public:
  static KeepsakeStore &instance();

  // Appends one keep to the index and to its book's Markdown file. Ok means
  // the keep is in the index; exportFailed() then says whether the Markdown
  // copy could not be written.
  StoreStatus append(const KeepRecord &record, bool storageReady);
  bool exportFailed() const { return exportFailed_; }

  // A keep that failed while the reader was closing could not be reported on
  // screen. The capture hook leaves the message here (a string literal) and
  // whichever screen comes first, the reader or the deck, takes and shows it.
  void noteUnreported(const char *message) { unreported_ = message; }
  const char *takeUnreported() {
    const char *message = unreported_;
    unreported_ = nullptr;
    return message;
  }

  // Finds the keeps (newest kMaxKeepsakes) and the imported quotes. RAM holds
  // only where each line starts.
  StoreStatus load(bool storageReady);
  void unload();

  // Cards: keeps newest first, then imported quotes in file order. Imported
  // quotes come back converted from UTF-8 to the reader's storage encoding.
  size_t count() const { return keepOffsets_.size() + importOffsets_.size(); }
  size_t keepCount() const { return keepOffsets_.size(); }
  bool isImported(size_t card) const { return card >= keepOffsets_.size(); }
  bool read(size_t card, KeepRecord &out);

  // Deletes a keep: rewrites the index without it, then rebuilds that book's
  // Markdown file from what is left. Reloads the card list. Ok means the keep
  // is gone from the index; exportFailed() then says whether the Markdown file
  // could not be rebuilt.
  StoreStatus remove(size_t card);

  // Every keep and imported quote on the card, oldest keep first. For the
  // Quotes standby face. Return false from fn to stop.
  using RecordFn = bool (*)(void *ctx, const KeepRecord &record);
  StoreStatus forEach(bool storageReady, RecordFn fn, void *ctx);

  struct Work;  // scratch buffers, defined in the .cpp

 private:
  KeepsakeStore() = default;
  bool ensureWork();
  void recoverIndex();
  bool scanFile(const char *path, uint32_t startOffset, LineReader::LineFn fn, void *ctx,
                uint32_t *danglingBytes, bool lastLineNeedsNoNewline);
  bool indexEndsCleanly(bool &clean);
  bool rewriteIndexWithout(uint32_t skipOffset);
  bool appendMarkdown(const KeepRecord &record);
  bool regenerateMarkdown(const char *stem);

  Work *work_ = nullptr;
  std::vector<uint32_t> keepOffsets_;    // oldest first, as in the file
  std::vector<uint32_t> importOffsets_;
  const char *unreported_ = nullptr;
  bool exportFailed_ = false;
};

}  // namespace lab::keepsake
