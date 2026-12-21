#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/rainstick/core/SandRaster.h"
#include "lab/rainstick/core/SandTimer.h"

// The tube's look: its palette from the theme, and its text over the sand in
// the footer slot (docs/lab-style.md: an immersive
// screen keeps its text in the header or footer slot). Up to three small boxes
// on rows 147..166: footer-left, footer-right, or one centred note that
// replaces both. The text is drawn once into the canvas; column() copies the
// canvas only inside the boxes, so the rest of the tube stays continuous.
namespace lab::rainstick {

class TubeOverlay {
 public:
  struct Content {
    String left;
    uint16_t leftColor = 0;
    String right;
    uint16_t rightColor = 0;
    String note;  // centred; replaces left and right
    uint16_t noteColor = 0;

    bool operator==(const Content &other) const {
      return left == other.left && leftColor == other.leftColor && right == other.right &&
             rightColor == other.rightColor && note == other.note && noteColor == other.noteColor;
    }
  };

  // Shows content (drawn into the canvas) when it differs from what is shown.
  // True when it changed: the caller owes the screen a frame.
  bool show(DisplayManager &display, const Content &content);
  // Draws the current content again: something else painted the canvas.
  void redraw(DisplayManager &display);
  void clear();
  bool empty() const { return boxCount_ == 0; }

  // Overwrites the pixels of column x that fall inside a box with the canvas
  // (panel order, row y at canvas + y * stride): the DisplayManager::ColumnFn
  // contract for rows yStart..yStart + count - 1.
  void column(const uint16_t *canvas, int stride, int x, int yStart, int count, uint16_t *out) const;

  // Flushes one frame: every column straight from the grid (no frame buffer),
  // the boxes from the canvas on top. Returns the flush time in ms.
  uint32_t flush(DisplayManager &display, const SandSim &sim, const SandPalette &palette);

 private:
  struct Box {
    int left = 0;   // inclusive
    int right = 0;  // inclusive
  };

  int drawText(DisplayManager &display, const String &text, int x, int maxW, uint16_t color, bool alignRight);

  static void columnThunk(void *ctx, int x, int yStart, int count, uint16_t *panelPixels);

  Content content_;
  Box boxes_[3];
  int boxCount_ = 0;
  // Valid during flush() only.
  const SandSim *sim_ = nullptr;
  SandPalette palette_;
  const uint16_t *canvas_ = nullptr;
  int stride_ = 0;
};

// The NO SPEAKER consequence, on the tube and in the options list.
constexpr char kWatchTheSand[] = " - WATCH THE SAND";

// What the footer slot may say, by priority: a problem note, a lost IMU, the
// timer, the entry hint; NO SPEAKER fills the left side whenever it is free.
struct TubeStatus {
  String problem;  // an accent note while not empty
  bool imuStale = false;
  TimerState timer = TimerState::Off;
  uint32_t timerMs = 0;  // shown as M:SS: the full duration when Idle, else what is left
  bool timeUp = false;   // the TIME UP note is still due
  bool turnOver = false; // stood on end with nothing on top (Idle: the sand end is down)
  bool hint = false;
  bool noSpeaker = false;  // the whole session: a silent Rainstick always says so
};
TubeOverlay::Content tubeFooter(const DisplayManager &display, const TubeStatus &status);

// Rebuilt every frame from the theme getters (so the night theme stays amber),
// in panel order. flash tints the background for one frame.
SandPalette tubePalette(const DisplayManager &display, bool flash);

}  // namespace lab::rainstick
