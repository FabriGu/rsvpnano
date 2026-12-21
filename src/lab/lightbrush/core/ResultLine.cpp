#include "lab/lightbrush/core/ResultLine.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "lab/core/LabFormat.h"

namespace lab::lightbrush {

namespace {

constexpr char kFieldGap[] = "  ";

// Appends gap + field when the line stays within the limit and the buffer.
size_t appendField(char *out, size_t size, size_t length, const char *field) {
  const size_t add = std::strlen(kFieldGap) + std::strlen(field);
  if (length + add > kResultMaxChars || length + add + 1 > size) {
    return length;
  }
  std::snprintf(out + length, size - length, "%s%s", kFieldGap, field);
  return length + add;
}

}  // namespace

const char *verdictWord(Verdict verdict) {
  switch (verdict) {
    case Verdict::Good: return "GOOD";
    case Verdict::TooFast: return "TOO FAST";
    case Verdict::Wider: return "SWING WIDER";
    case Verdict::Timed: return "TIMED";
    case Verdict::NoSweep:
    default: return kProblemNoSweep;
  }
}

size_t formatResult(Verdict verdict, const SweepStats &stats, int take, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  size_t length = static_cast<size_t>(std::snprintf(out, size, "%s", verdictWord(verdict)));
  if (length >= size) {
    return size - 1;
  }
  if (verdict == Verdict::NoSweep) {
    return length;
  }

  char field[24];
  char seconds[12];
  core::formatSeconds(stats.durationMs, seconds, sizeof(seconds));
  std::snprintf(field, sizeof(field), "%s S", seconds);
  length = appendField(out, size, length, field);
  if (!stats.timed) {
    std::snprintf(field, sizeof(field), "%d DEG", static_cast<int>(std::lround(stats.sweptDeg)));
    length = appendField(out, size, length, field);
  }
  std::snprintf(field, sizeof(field), "%d/%d COLS", stats.columnsShown, stats.columns);
  length = appendField(out, size, length, field);
  std::snprintf(field, sizeof(field), "TAKE %d", take);
  return appendField(out, size, length, field);
}

}  // namespace lab::lightbrush
