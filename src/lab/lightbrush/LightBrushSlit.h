#pragma once

#include <Arduino.h>

#include <algorithm>

#include "display/DisplayManager.h"
#include "lab/hal/LabSound.h"
#include "lab/lightbrush/core/ColumnPacer.h"
#include "lab/lightbrush/core/Patterns.h"
#include "lab/lightbrush/core/SlitLayout.h"
#include "lab/lightbrush/core/SweepTracker.h"
#include "lab/lightbrush/core/TextStrip.h"

namespace lab::lightbrush {

// Draws the lit slit and owns the light: redraw pacing and the backlight. One
// image column is one flushColumnsDirect call of about 640 x 16 pixels that
// never reads the canvas. The backlight changes only when its level does.
class SlitPainter {
 public:
  // The band across the short side, and where the picture sits along the bar.
  void configure(int slitPx, bool topAtHighX) {
    slitBand(slitPx, top_, bottom_);
    const SlitLayout layout = makeLayout(topAtHighX);
    for (int x = 0; x < kWandLengthPx; ++x) {
      rowForX_[x] = static_cast<int8_t>(rowForX(layout, x));
    }
  }

  // The whole screen black: the armed state shows nothing else.
  void blackScreen(DisplayManager &display) {
    display.canvasFillRect(0, 0, display.canvasWidth(), display.canvasHeight(), kBlack);
    display.canvasFlush();
    onSlit_ = SlitCommand();
  }

  // The whole slit in one colour: black, or the countdown flash.
  void solid(DisplayManager &display, uint16_t color) {
    solidPanel_ = DisplayManager::toPanel(color);
    solid_ = true;
    display.flushColumnsDirect(top_, bottom_, &SlitPainter::fill, this);
    onSlit_ = SlitCommand();
  }

  // One column of the strip, or a black slit when the command is dark.
  // reversed: the tracker's column 0 is the strip's last column (the sweep
  // goes camera-right to camera-left, or Mirror is on).
  void column(DisplayManager &display, const Strip &strip, const SlitCommand &command, bool reversed) {
    const int index = reversed ? strip.columns - 1 - command.column : command.column;
    for (int row = 0; row < kStripRows; ++row) {
      rowPanel_[row] = DisplayManager::toPanel(command.lit ? strip.at(index, row) : kBlack);
    }
    solid_ = false;
    display.flushColumnsDirect(top_, bottom_, &SlitPainter::fill, this);
  }

  void resetPacing() {
    pacer_.reset();
    maxFlushUs_ = 0;
  }

  // Shows the tracker's command when a redraw is due. Columns are never
  // queued: whatever column the angle is on then is the one drawn.
  void paint(DisplayManager &display, const Strip &strip, SweepTracker &tracker, bool reversed, uint32_t nowUs) {
    const SlitCommand command = tracker.command();
    if (!redrawDue(command, onSlit_, pacer_, nowUs)) {
      return;
    }
    const uint32_t startUs = micros();
    column(display, strip, command, reversed);
    const uint32_t flushUs = micros() - startUs;
    pacer_.shown(startUs, flushUs);
    tracker.noteShown(command);
    onSlit_ = command;
    maxFlushUs_ = std::max(maxFlushUs_, flushUs);
  }

  // The slowest redraw of the pass (it sets the real column rate over 16.7 ms).
  uint32_t maxFlushUs() const { return maxFlushUs_; }

  void backlight(DisplayManager &display, uint8_t percent) {
    if (percent != backlight_) {
      backlight_ = percent;
      display.setBrightnessPercent(percent);
    }
  }
  void forgetBacklight() { backlight_ = 0; }  // someone else set it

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
  ColumnPacer pacer_;
  SlitCommand onSlit_;  // what the slit shows now
  uint32_t maxFlushUs_ = 0;
  uint8_t backlight_ = 0;
};

// The armed countdown: kCountdownBeats Beat cues kCountdownIntervalMs apart,
// each with a kCountdownFlashMs slit flash in a dim accent, so it also works
// with no speaker.
class Countdown {
 public:
  void start(uint32_t nowMs) {
    startMs_ = nowMs;
    beats_ = 0;
    flashOn_ = false;
  }
  void forgetFlash() { flashOn_ = false; }  // the screen was repainted
  uint32_t elapsedMs(uint32_t nowMs) const { return nowMs - startMs_; }

  // Plays the beats; true once they are all done and the last flash is off.
  bool update(DisplayManager &display, SlitPainter &slit, uint32_t nowMs) {
    if (flashOn_ && nowMs - flashMs_ >= kCountdownFlashMs) {
      slit.solid(display, kBlack);
      flashOn_ = false;
    }
    if (beats_ < kCountdownBeats) {
      if (elapsedMs(nowMs) >= beats_ * kCountdownIntervalMs) {
        sound::cue(core::Cue::Beat);
        slit.solid(display, scaleColor(display.themeFocus(), kCountdownFlashLevel));
        flashOn_ = true;
        flashMs_ = millis();
        ++beats_;
      }
      return false;
    }
    return elapsedMs(nowMs) >= kCountdownMs && !flashOn_;
  }

 private:
  uint32_t startMs_ = 0;
  uint32_t flashMs_ = 0;
  uint8_t beats_ = 0;
  bool flashOn_ = false;
};

}  // namespace lab::lightbrush
