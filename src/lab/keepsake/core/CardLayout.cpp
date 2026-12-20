#include "lab/keepsake/core/CardLayout.h"

#include <cstring>

namespace lab::keepsake {

namespace {

constexpr char kEllipsisTail[] = " ...";
constexpr size_t kEllipsisTailLength = 4;

// Wraps greedily. With `forceFit`, text that would need a fourth line is cut
// (truncated) and an overlong single word is accepted on a line of its own.
bool wrap(const char *text, uint8_t scalePercent, int maxWidthPx, MeasureFn measure, void *ctx,
          bool forceFit, CardLayout &out) {
  out = CardLayout{};
  out.scalePercent = scalePercent;
  if (text == nullptr || measure == nullptr) {
    return false;
  }

  const size_t textLength = std::strlen(text);
  size_t cursor = 0;
  while (cursor < textLength && text[cursor] == ' ') {
    ++cursor;
  }

  size_t lineStart = cursor;
  size_t lineEnd = cursor;  // exclusive end of the words accepted on this line
  while (cursor < textLength) {
    size_t wordEnd = cursor;
    while (wordEnd < textLength && text[wordEnd] != ' ') {
      ++wordEnd;
    }

    const bool lineEmpty = lineEnd == lineStart;
    const size_t candidateLength = wordEnd - lineStart;
    const bool fits = candidateLength <= kCardLineMaxBytes &&
                      measure(ctx, text + lineStart, candidateLength, scalePercent) <= maxWidthPx;
    if (fits || (lineEmpty && forceFit)) {
      lineEnd = wordEnd > lineStart + kCardLineMaxBytes ? lineStart + kCardLineMaxBytes : wordEnd;
    } else if (lineEmpty) {
      return false;  // one word wider than the card
    } else {
      // Close this line; the word opens the next one.
      if (out.lineCount == kCardMaxLines - 1) {
        // No next line to open.
        if (!forceFit) {
          return false;
        }
        out.truncated = true;
        break;
      }
      out.lines[out.lineCount].start = static_cast<uint16_t>(lineStart);
      out.lines[out.lineCount].length = static_cast<uint16_t>(lineEnd - lineStart);
      ++out.lineCount;
      lineStart = cursor;
      lineEnd = cursor;
      continue;  // measure the same word again on the new line
    }

    cursor = wordEnd;
    while (cursor < textLength && text[cursor] == ' ') {
      ++cursor;
    }
  }

  if (lineEnd > lineStart) {
    out.lines[out.lineCount].start = static_cast<uint16_t>(lineStart);
    out.lines[out.lineCount].length = static_cast<uint16_t>(lineEnd - lineStart);
    ++out.lineCount;
  }

  if (out.truncated && out.lineCount > 0) {
    // Make room for " ..." on the last line by dropping words from its end.
    CardLine &last = out.lines[out.lineCount - 1];
    char probe[kCardLineMaxBytes + kEllipsisTailLength + 1];
    while (last.length > 0) {
      std::memcpy(probe, text + last.start, last.length);
      std::memcpy(probe + last.length, kEllipsisTail, kEllipsisTailLength);
      if (measure(ctx, probe, last.length + kEllipsisTailLength, scalePercent) <= maxWidthPx) {
        break;
      }
      size_t shorter = last.length;
      while (shorter > 0 && text[last.start + shorter - 1] != ' ') {
        --shorter;
      }
      while (shorter > 0 && text[last.start + shorter - 1] == ' ') {
        --shorter;
      }
      if (shorter == 0) {
        break;  // a single word: leave it, the "..." may clip
      }
      last.length = static_cast<uint16_t>(shorter);
    }
  }
  return out.lineCount > 0;
}

}  // namespace

bool wrapCard(const char *text, uint8_t scalePercent, int maxWidthPx, MeasureFn measure, void *ctx,
              CardLayout &out) {
  return wrap(text, scalePercent, maxWidthPx, measure, ctx, false, out);
}

CardLayout layoutCard(const char *text, int maxWidthPx, MeasureFn measure, void *ctx) {
  CardLayout layout;
  for (size_t i = 0; i < kCardScaleCount; ++i) {
    if (wrapCard(text, kCardScalePercents[i], maxWidthPx, measure, ctx, layout)) {
      return layout;
    }
  }
  wrap(text, kCardScalePercents[kCardScaleCount - 1], maxWidthPx, measure, ctx, true, layout);
  return layout;
}

}  // namespace lab::keepsake
