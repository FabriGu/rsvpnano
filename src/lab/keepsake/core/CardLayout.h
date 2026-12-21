#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/keepsake/core/KeepsakeTuning.h"

namespace lab::keepsake {

// Width in pixels of `length` bytes of `text` at a serif scale, and the line
// height at a scale. The deck answers with DisplayManager; tests use a fake font.
using MeasureFn = int (*)(void *ctx, const char *text, size_t length, uint8_t scalePercent);
using LineHeightFn = int (*)(void *ctx, uint8_t scalePercent);

struct CardLine {
  uint16_t start = 0;   // byte offset into the text
  uint16_t length = 0;
};

struct CardLayout {
  uint8_t scalePercent = 0;
  uint8_t lineCount = 0;
  CardLine lines[kCardLinesCap];
  int lineHeight = 0;
  int height = 0;          // all lines including the gaps between them
  bool truncated = false;  // the text did not fit: draw " ..." after the last line
};

// Where a quote has to fit: width, height, and a line limit of its own (the
// Quotes face keeps to kFaceMaxLines whatever the height allows).
struct CardBox {
  int widthPx = kCardTextWidthPx;
  int heightPx = kCardAreaHeight;
  size_t maxLines = kCardLinesCap;
};

// Longest line (bytes) the layout handles; a card line at the smallest scale
// is far shorter.
constexpr size_t kCardLineMaxBytes = 240;

// Lines of lineHeightPx that fit in heightPx with kCardLineGapPx between them
// (floor((height + gap) / (lineHeight + gap))), at most kCardLinesCap.
size_t linesThatFit(int heightPx, int lineHeightPx);

// Greedy word wrap of `text` at one scale into at most maxLines lines of
// maxWidthPx. Returns false when it does not fit (too many lines, or a single
// word wider than a line).
bool wrapCard(const char *text, uint8_t scalePercent, int maxWidthPx, size_t maxLines,
              MeasureFn measure, void *ctx, CardLayout &out);

// The largest of kCardScalePercents whose wrapped block fits the box (its line
// limit and its height). When none does, the smallest scale is used and the
// text is cut after the last line that fits, leaving room for " ..."
// (truncated = true).
CardLayout layoutCard(const char *text, const CardBox &box, MeasureFn measure,
                      LineHeightFn lineHeight, void *ctx);

}  // namespace lab::keepsake
