#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/lightbrush/core/SlitLayout.h"
#include "lab/lightbrush/core/SweepTracker.h"
#include "lab/lightbrush/core/TextStrip.h"

namespace lab::lightbrush {

// Draws the lit slit. One image column is one flushColumnsDirect call of about
// 640 x 16 pixels that never reads the canvas. Everything is done with pixels:
// the backlight is set once when arming and never changed per column.
class SlitPainter {
 public:
  // The band across the short side, and where the picture sits along the bar.
  void configure(int slitPx, bool topAtHighX, bool gripInset) {
    slitBand(slitPx, top_, bottom_);
    const SlitLayout layout = makeLayout(topAtHighX, gripInset);
    for (int x = 0; x < kWandLengthPx; ++x) {
      rowForX_[x] = static_cast<int8_t>(rowForX(layout, x));
    }
  }

  // The whole screen black: the armed state shows nothing else.
  void blackScreen(DisplayManager &display) {
    display.canvasFillRect(0, 0, display.canvasWidth(), display.canvasHeight(), kBlack);
    display.canvasFlush();
  }

  // One column of the strip, or a black slit when the command is dark.
  void column(DisplayManager &display, const Strip &strip, const SlitCommand &command) {
    for (int row = 0; row < kStripRows; ++row) {
      rowPanel_[row] = DisplayManager::toPanel(command.lit ? strip.at(command.column, row) : kBlack);
    }
    solid_ = false;
    display.flushColumnsDirect(top_, bottom_, &SlitPainter::fill, this);
  }

  // The whole slit in one colour: black, or the countdown flash.
  void solid(DisplayManager &display, uint16_t color) {
    solidPanel_ = DisplayManager::toPanel(color);
    solid_ = true;
    display.flushColumnsDirect(top_, bottom_, &SlitPainter::fill, this);
  }

 private:
  // DisplayManager::ColumnFn: `count` pixels across the slit at logical x.
  static void fill(void *ctx, int x, int, int count, uint16_t *panelPixels) {
    const SlitPainter &self = *static_cast<SlitPainter *>(ctx);
    uint16_t pixel = self.solidPanel_;
    if (!self.solid_) {
      const int row = x >= 0 && x < kWandLengthPx ? self.rowForX_[x] : -1;
      pixel = row < 0 ? DisplayManager::toPanel(kBlack) : self.rowPanel_[row];
    }
    for (int i = 0; i < count; ++i) {
      panelPixels[i] = pixel;
    }
  }

  int top_ = kSlitCenterY - kSlitThinPx / 2;
  int bottom_ = kSlitCenterY + kSlitThinPx / 2;
  int8_t rowForX_[kWandLengthPx] = {};
  uint16_t rowPanel_[kStripRows] = {};
  uint16_t solidPanel_ = 0;
  bool solid_ = true;
};

}  // namespace lab::lightbrush
