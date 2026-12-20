#include "lab/keepsake/KeepsakeStore.h"

#include <cstring>

#include "board/BoardStorage.h"
#include "lab/hal/WallClock.h"
#include "lab/keepsake/KeepsakeAlloc.h"
#include "storage/fs/StorageFiles.h"
#include "text/TextNormalizer.h"

namespace lab::keepsake {

// One index line, one encoded line or Markdown block, one read chunk and one
// parsed keep. In PSRAM (see KeepsakeAlloc.h).
struct KeepsakeStore::Work {
  char line[kMaxLineBytes];
  char encoded[kMaxMarkdownBytes];  // an index line or a UTF-8 Markdown block, whichever is larger
  char chunk[512];
  KeepRecord record;
};

namespace {

constexpr char kTag[] = "keepsake";
constexpr char kDirectory[] = "/keepsakes";
constexpr char kIndexPath[] = "/keepsakes/index.tsv";
constexpr char kIndexTempPath[] = "/keepsakes/index.tmp";
constexpr char kQuotesPath[] = "/keepsakes/quotes.txt";
constexpr uint32_t kNoOffset = 0xFFFFFFFFu;
constexpr size_t kTsvTabCount = 6;  // seven fields

static_assert(kMaxMarkdownBytes >= kMaxLineBytes, "Work::encoded must hold an index line too");

fs::FS &card() { return Board::Storage::filesystem(); }

// quotes.txt is written on a computer, so it is UTF-8, with curly quotes and
// long dashes if it was pasted from the web. The deck and the standby face
// draw with the reader's fonts, one glyph per byte: the line is converted the
// way book text is, before it is parsed. (A byte-order mark is dropped by the
// conversion; " -- " is plain ASCII and survives it.)
bool parseImportedLine(const char *line, KeepRecord &out) {
  const String shown = RsvpText::normalizeDisplayText(String(line));
  return parseQuoteLine(shown.c_str(), shown.length(), out);
}

bool writeAll(File &file, const char *data, size_t length) {
  return length > 0 && file.write(reinterpret_cast<const uint8_t *>(data), length) == length;
}

String markdownPath(const char *stem) { return String(kDirectory) + "/" + stem + ".md"; }

// FAT file names do not distinguish case, so neither does this.
bool sameStem(const char *a, const char *b) {
  for (;; ++a, ++b) {
    const char x = (*a >= 'a' && *a <= 'z') ? static_cast<char>(*a - 32) : *a;
    const char y = (*b >= 'a' && *b <= 'z') ? static_cast<char>(*b - 32) : *b;
    if (x != y) {
      return false;
    }
    if (x == '\0') {
      return true;
    }
  }
}

// --- LineReader callbacks -----------------------------------------------------

struct OffsetScan {
  std::vector<uint32_t> *offsets;
  size_t limit;
  bool index;         // index.tsv (keep the newest) or quotes.txt (keep the first)
  uint32_t rejected;
};

bool collectOffset(void *ctx, uint32_t offset, const char *line, size_t length) {
  OffsetScan *scan = static_cast<OffsetScan *>(ctx);
  if (scan->index) {
    size_t tabs = 0;
    for (size_t i = 0; i < length; ++i) {
      tabs += line[i] == '\t' ? 1 : 0;
    }
    if (tabs != kTsvTabCount) {
      ++scan->rejected;  // damaged or half-written: never shown
      return true;
    }
  } else {
    bool blank = true;
    for (size_t i = 0; i < length && blank; ++i) {
      const unsigned char c = static_cast<unsigned char>(line[i]);
      blank = c <= ' ' || c == 0xEF || c == 0xBB || c == 0xBF;  // spaces or a byte-order mark
    }
    if (blank) {
      return true;
    }
  }

  if (scan->offsets->size() >= scan->limit) {
    if (!scan->index) {
      return false;  // enough imported quotes
    }
    scan->offsets->erase(scan->offsets->begin());  // the newest keeps win
  }
  scan->offsets->push_back(offset);
  return true;
}

struct ReadOne {
  KeepRecord *out;
  bool imported;
  bool ok;
};

bool parseFirstLine(void *ctx, uint32_t, const char *line, size_t length) {
  ReadOne *one = static_cast<ReadOne *>(ctx);
  one->ok = one->imported ? parseImportedLine(line, *one->out)
                          : parseTsvLine(line, length, *one->out);
  return false;
}

struct CopyLines {
  File *out;
  uint32_t skipOffset;
  bool ok;
};

bool copyLine(void *ctx, uint32_t offset, const char *line, size_t length) {
  CopyLines *copy = static_cast<CopyLines *>(ctx);
  if (offset == copy->skipOffset || length == 0) {
    return true;
  }
  if (!writeAll(*copy->out, line, length) || copy->out->write('\n') != 1) {
    copy->ok = false;
    return false;
  }
  return true;
}

struct Regenerate {
  KeepsakeStore::Work *work;
  const char *stem;
  String path;
  File file;
  bool opened;
  bool ok;
  size_t blocks;
};

struct Each {
  KeepsakeStore::Work *work;
  KeepsakeStore::RecordFn fn;
  void *ctx;
  bool imported;
  bool stopped;
  size_t seen;
};

bool regenerateLine(void *ctx, uint32_t, const char *line, size_t length) {
  Regenerate *job = static_cast<Regenerate *>(ctx);
  KeepRecord &record = job->work->record;
  if (!parseTsvLine(line, length, record)) {
    return true;
  }
  char stem[kMaxFileTitleChars + 1];
  fileTitle(record.title, stem, sizeof(stem));
  if (!sameStem(stem, job->stem)) {
    return true;
  }
  if (!job->opened) {
    job->opened = true;
    job->file = card().open(job->path, FILE_WRITE);
    const size_t headerLength =
        encodeMarkdownHeader(record.title, job->work->encoded, sizeof(job->work->encoded));
    if (!job->file || !writeAll(job->file, job->work->encoded, headerLength)) {
      job->ok = false;
      return false;
    }
  }
  const size_t blockLength = encodeMarkdownBlock(record, clock::tzOffsetMinutes(), job->work->encoded,
                                                 sizeof(job->work->encoded));
  if (!writeAll(job->file, job->work->encoded, blockLength)) {
    job->ok = false;
    return false;
  }
  ++job->blocks;
  return true;
}

bool eachLine(void *ctx, uint32_t, const char *line, size_t length) {
  Each *each = static_cast<Each *>(ctx);
  KeepRecord &record = each->work->record;
  const bool parsed = each->imported ? parseImportedLine(line, record)
                                     : parseTsvLine(line, length, record);
  if (!parsed) {
    return true;
  }
  if (each->imported && ++each->seen > kMaxImportedQuotes) {
    return false;
  }
  if (!each->fn(each->ctx, record)) {
    each->stopped = true;
    return false;
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------------------

KeepsakeStore &KeepsakeStore::instance() {
  static KeepsakeStore store;
  return store;
}

bool KeepsakeStore::ensureWork() {
  if (work_ == nullptr) {
    work_ = allocateBuffers<Work>("the keepsake store");
  }
  return work_ != nullptr;
}

// A delete replaces index.tsv with index.tmp in two steps (remove, rename). If
// power went between them the keeps are in index.tmp; put them back. A
// leftover index.tmp next to a live index.tsv is an unfinished rewrite.
void KeepsakeStore::recoverIndex() {
  if (!StorageFiles::fileExists(kIndexTempPath)) {
    return;
  }
  if (StorageFiles::fileExists(kIndexPath)) {
    Serial.println("[keepsake] discarding an unfinished index.tmp");
    if (!card().remove(kIndexTempPath)) {
      Serial.println("[keepsake] could not remove index.tmp");
    }
    return;
  }
  if (card().rename(kIndexTempPath, kIndexPath)) {
    Serial.println("[keepsake] recovered index.tsv from index.tmp");
  } else {
    Serial.println("[keepsake] index.tsv is missing and index.tmp could not be renamed");
  }
}

// `lastLineNeedsNoNewline`: true for quotes.txt, which a person saves from an
// editor, often without a final newline. False for index.tsv, where a line
// without its newline is a keep that power loss cut short.
bool KeepsakeStore::scanFile(const char *path, uint32_t startOffset, LineReader::LineFn fn,
                             void *ctx, uint32_t *danglingBytes, bool lastLineNeedsNoNewline) {
  File file = card().open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    Serial.printf("[keepsake] cannot open %s\n", path);
    if (file) {
      file.close();
    }
    return false;
  }
  if (startOffset > 0 && !file.seek(startOffset)) {
    Serial.printf("[keepsake] cannot seek to %lu in %s\n", static_cast<unsigned long>(startOffset), path);
    file.close();
    return false;
  }

  LineReader reader(work_->line, sizeof(work_->line));
  bool stopped = false;
  for (;;) {
    const size_t got = file.read(reinterpret_cast<uint8_t *>(work_->chunk), sizeof(work_->chunk));
    if (got == 0 || got > sizeof(work_->chunk)) {
      break;  // end of file (a read error also ends here: the lines so far stand)
    }
    if (!reader.feed(work_->chunk, got, fn, ctx)) {
      stopped = true;  // the callback has what it wanted
      break;
    }
  }
  file.close();
  if (!stopped && lastLineNeedsNoNewline) {
    reader.flush(fn, ctx);
  }

  if (danglingBytes != nullptr) {
    *danglingBytes = reader.danglingBytes();
  }
  if (reader.skippedLines() > 0) {
    Serial.printf("[keepsake] %s: %lu over-long line(s) skipped\n", path,
                  static_cast<unsigned long>(reader.skippedLines()));
  }
  return true;
}

StoreStatus KeepsakeStore::load(bool storageReady) {
  unload();
  if (!storageReady) {
    return StoreStatus::NoCard;
  }
  if (!ensureWork()) {
    return StoreStatus::IoError;
  }
  recoverIndex();

  if (StorageFiles::fileExists(kIndexPath)) {
    keepOffsets_.reserve(64);
    OffsetScan scan{&keepOffsets_, kMaxKeepsakes, true, 0};
    uint32_t dangling = 0;
    if (!scanFile(kIndexPath, 0, collectOffset, &scan, &dangling, false)) {
      unload();
      return StoreStatus::IoError;
    }
    if (scan.rejected > 0) {
      Serial.printf("[keepsake] index.tsv: %lu damaged line(s) ignored\n",
                    static_cast<unsigned long>(scan.rejected));
    }
    if (dangling > 0) {
      Serial.printf("[keepsake] index.tsv ends with %lu bytes of an unfinished line; ignored\n",
                    static_cast<unsigned long>(dangling));
    }
  }

  if (StorageFiles::fileExists(kQuotesPath)) {
    OffsetScan scan{&importOffsets_, kMaxImportedQuotes, false, 0};
    if (!scanFile(kQuotesPath, 0, collectOffset, &scan, nullptr, true)) {
      // The keeps are still good; say so and carry on without the imports.
      Serial.println("[keepsake] quotes.txt could not be read; imported quotes are off");
      importOffsets_.clear();
    }
  }
  Serial.printf("[keepsake] loaded keeps=%u imported=%u\n", static_cast<unsigned>(keepOffsets_.size()),
                static_cast<unsigned>(importOffsets_.size()));
  return StoreStatus::Ok;
}

void KeepsakeStore::unload() {
  keepOffsets_.clear();
  importOffsets_.clear();
}

bool KeepsakeStore::read(size_t cardIndex, KeepRecord &out) {
  if (cardIndex >= count() || !ensureWork()) {
    return false;
  }
  const bool imported = isImported(cardIndex);
  const uint32_t offset = imported ? importOffsets_[cardIndex - keepOffsets_.size()]
                                   : keepOffsets_[keepOffsets_.size() - 1 - cardIndex];
  ReadOne one{&out, imported, false};
  if (!scanFile(imported ? kQuotesPath : kIndexPath, offset, parseFirstLine, &one, nullptr, imported)) {
    return false;
  }
  if (!one.ok) {
    Serial.printf("[keepsake] line at %lu of %s is not a %s\n", static_cast<unsigned long>(offset),
                  imported ? kQuotesPath : kIndexPath, imported ? "quote" : "keep");
  }
  return one.ok;
}

// True when the index is missing, empty or ends with a newline. A file that
// ends mid-line was cut short by a power loss while a keep was being written.
bool KeepsakeStore::indexEndsCleanly(bool &clean) {
  clean = true;
  if (!StorageFiles::fileExists(kIndexPath)) {
    return true;
  }
  File file = card().open(kIndexPath, FILE_READ);
  if (!file) {
    return false;
  }
  const size_t size = file.size();
  bool ok = true;
  if (size > 0) {
    ok = file.seek(size - 1);
    clean = ok && file.read() == '\n';
  }
  file.close();
  return ok;
}

// Copies every complete line except the one at skipOffset into index.tmp and
// swaps it in. An unfinished last line is dropped on the way.
bool KeepsakeStore::rewriteIndexWithout(uint32_t skipOffset) {
  if (StorageFiles::fileExists(kIndexTempPath) && !card().remove(kIndexTempPath)) {
    Serial.println("[keepsake] could not clear index.tmp");
    return false;
  }
  File temp = card().open(kIndexTempPath, FILE_WRITE);
  if (!temp) {
    Serial.println("[keepsake] could not create index.tmp");
    return false;
  }
  CopyLines copy{&temp, skipOffset, true};
  const bool scanned = scanFile(kIndexPath, 0, copyLine, &copy, nullptr, false);
  temp.close();
  if (!scanned || !copy.ok) {
    Serial.println("[keepsake] writing index.tmp failed; the index is unchanged");
    card().remove(kIndexTempPath);
    return false;
  }
  if (!card().remove(kIndexPath)) {
    Serial.println("[keepsake] could not replace index.tsv; the index is unchanged");
    card().remove(kIndexTempPath);
    return false;
  }
  if (!card().rename(kIndexTempPath, kIndexPath)) {
    // The keeps are safe in index.tmp; recoverIndex() renames it next time.
    Serial.println("[keepsake] could not rename index.tmp to index.tsv; will retry on next use");
    return false;
  }
  return true;
}

bool KeepsakeStore::appendMarkdown(const KeepRecord &record) {
  char stem[kMaxFileTitleChars + 1];
  fileTitle(record.title, stem, sizeof(stem));
  const String path = markdownPath(stem);
  const bool fresh = !StorageFiles::fileExistsWithBytes(path);

  File file = card().open(path, FILE_APPEND);
  if (!file) {
    Serial.printf("[keepsake] cannot open %s\n", path.c_str());
    return false;
  }
  bool ok = true;
  if (fresh) {
    ok = writeAll(file, work_->encoded,
                  encodeMarkdownHeader(record.title, work_->encoded, sizeof(work_->encoded)));
  }
  if (ok) {
    ok = writeAll(file, work_->encoded,
                  encodeMarkdownBlock(record, clock::tzOffsetMinutes(), work_->encoded,
                                      sizeof(work_->encoded)));
  }
  file.close();
  if (!ok) {
    Serial.printf("[keepsake] writing %s failed\n", path.c_str());
  }
  return ok;
}

// Rebuilds one book's Markdown file from the index. No keeps left for it:
// the file is removed.
bool KeepsakeStore::regenerateMarkdown(const char *stem) {
  Regenerate job{work_, stem, markdownPath(stem), File(), false, true, 0};
  const bool scanned =
      !StorageFiles::fileExists(kIndexPath) ||
      scanFile(kIndexPath, 0, regenerateLine, &job, nullptr, false);
  if (job.file) {
    job.file.close();
  }
  if (!scanned || !job.ok) {
    Serial.printf("[keepsake] could not rebuild %s\n", job.path.c_str());
    return false;
  }
  if (job.blocks == 0 && StorageFiles::fileExists(job.path) && !card().remove(job.path)) {
    Serial.printf("[keepsake] could not remove the now-empty %s\n", job.path.c_str());
    return false;
  }
  return true;
}

StoreStatus KeepsakeStore::append(const KeepRecord &record, bool storageReady) {
  exportFailed_ = false;
  if (!storageReady) {
    Serial.println("[keepsake] keep not saved: no SD card");
    return StoreStatus::NoCard;
  }
  if (!ensureWork()) {
    return StoreStatus::IoError;
  }
  if (!StorageFiles::directoryExists(kDirectory) && !StorageFiles::ensureDirectory(kDirectory, kTag)) {
    Serial.println("[keepsake] keep not saved: cannot create /keepsakes");
    return StoreStatus::IoError;
  }
  recoverIndex();

  bool clean = true;
  if (!indexEndsCleanly(clean)) {
    Serial.println("[keepsake] keep not saved: index.tsv cannot be read");
    return StoreStatus::IoError;
  }
  if (!clean) {
    // Appending now would glue the new keep onto the broken line and lose both.
    Serial.println("[keepsake] index.tsv ends mid-line (power loss?); dropping the broken line");
    if (!rewriteIndexWithout(kNoOffset)) {
      return StoreStatus::IoError;
    }
  }

  const size_t length = encodeTsvLine(record, work_->encoded, sizeof(work_->encoded));
  if (length == 0) {
    Serial.println("[keepsake] keep not saved: empty or too long to encode");
    return StoreStatus::IoError;
  }
  File index = card().open(kIndexPath, FILE_APPEND);
  if (!index) {
    Serial.println("[keepsake] keep not saved: cannot open index.tsv");
    return StoreStatus::IoError;
  }
  const bool written = writeAll(index, work_->encoded, length);
  index.close();
  if (!written) {
    Serial.println("[keepsake] keep not saved: writing index.tsv failed (card full?)");
    return StoreStatus::IoError;
  }

  exportFailed_ = !appendMarkdown(record);
  Serial.printf("[keepsake] kept word=%lu book=%s%s\n", static_cast<unsigned long>(record.wordIndex),
                record.bookPath, exportFailed_ ? " (Markdown export failed)" : "");
  return StoreStatus::Ok;
}

StoreStatus KeepsakeStore::remove(size_t cardIndex) {
  exportFailed_ = false;
  if (cardIndex >= keepOffsets_.size() || !ensureWork()) {
    return StoreStatus::IoError;  // imported quotes are read-only
  }
  // The book's Markdown stem, before the line is gone.
  char stem[kMaxFileTitleChars + 1] = {};
  const bool haveStem = read(cardIndex, work_->record);
  if (haveStem) {
    fileTitle(work_->record.title, stem, sizeof(stem));
  }

  const uint32_t offset = keepOffsets_[keepOffsets_.size() - 1 - cardIndex];
  if (!rewriteIndexWithout(offset)) {
    load(true);
    return StoreStatus::IoError;
  }
  Serial.printf("[keepsake] deleted the keep at %lu\n", static_cast<unsigned long>(offset));

  // The export must not keep a quote the index no longer has.
  const bool exported = !haveStem || regenerateMarkdown(stem);
  const StoreStatus reloaded = load(true);
  exportFailed_ = !exported;
  return reloaded;
}

StoreStatus KeepsakeStore::forEach(bool storageReady, RecordFn fn, void *ctx) {
  if (!storageReady) {
    return StoreStatus::NoCard;
  }
  if (fn == nullptr || !ensureWork()) {
    return StoreStatus::IoError;
  }
  recoverIndex();

  Each each{work_, fn, ctx, false, false, 0};
  if (StorageFiles::fileExists(kIndexPath) &&
      !scanFile(kIndexPath, 0, eachLine, &each, nullptr, false)) {
    return StoreStatus::IoError;
  }
  if (each.stopped) {
    return StoreStatus::Ok;
  }
  each.imported = true;
  if (StorageFiles::fileExists(kQuotesPath) &&
      !scanFile(kQuotesPath, 0, eachLine, &each, nullptr, true)) {
    Serial.println("[keepsake] quotes.txt could not be read; imported quotes are off");
  }
  return StoreStatus::Ok;
}

}  // namespace lab::keepsake
