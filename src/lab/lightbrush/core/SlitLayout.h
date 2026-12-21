#pragma once

#include <cmath>

#include "lab/lightbrush/core/LightBrushTuning.h"

// Where the picture sits on the bar. The bar is held upright, so logical x
// (the long side) runs up the photo: one image column is 7 cells spread along
// x, and the slit is a thin band across logical y.
namespace lab::lightbrush {

struct SlitLayout {
  int imageStart = 0;                               // first logical x that carries the picture
  int imageLength = kWandLengthPx - kGripInsetPx;   // how many x carry it
  bool topAtHighX = false;                          // row 0 sits at the x = 639 end
};

// The slit band [top, bottom) for a width in pixels, centred on kSlitCenterY.
inline void slitBand(int slitPx, int &top, int &bottom) {
  top = kSlitCenterY - slitPx / 2;
  bottom = top + slitPx;
}

// The picture uses the pixels nearest the top end; the kGripInsetPx at the
// hand (bottom) end stay black.
inline SlitLayout makeLayout(bool topAtHighX) {
  SlitLayout layout;
  layout.topAtHighX = topAtHighX;
  layout.imageStart = topAtHighX ? kWandLengthPx - layout.imageLength : 0;
  return layout;
}

// Image row 0..6 shown at logical x, or -1 where the bar stays black: outside
// the picture, and the last kRowGapPx of every row cell (the dark gap between
// rows that gives the photo its dot-matrix look).
inline int rowForX(const SlitLayout &layout, int x) {
  const int offset = x - layout.imageStart;
  if (offset < 0 || offset >= layout.imageLength || layout.imageLength <= 0) {
    return -1;
  }
  const int fromTop = layout.topAtHighX ? layout.imageLength - 1 - offset : offset;
  const int row = fromTop * kStripRows / layout.imageLength;
  // First offset of the next cell: the smallest f with f * 7 / length > row.
  const int cellEnd = ((row + 1) * layout.imageLength + kStripRows - 1) / kStripRows;
  return fromTop >= cellEnd - kRowGapPx ? -1 : row;
}

// Which end is up, from gravity along the long side (lab::longAxisG: positive
// means gravity pulls toward +x, so the x = 639 end is DOWN and row 0 belongs
// at x = 0). A bar that is not clearly upright keeps the last answer.
inline bool senseTopAtHighX(float longAxisG, bool lastTopAtHighX) {
  if (std::fabs(longAxisG) < kUprightMinG) {
    return lastTopAtHighX;
  }
  return longAxisG < 0.0f;
}

}  // namespace lab::lightbrush
