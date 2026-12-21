#include "lab/rainstick/TubeOverlay.h"

#include "lab/core/LabFormat.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

namespace lab::rainstick {

namespace {

constexpr int kBoxTop = 147;     // the footer text row (150, 14 px tall) with 3 px above...
constexpr int kBoxBottom = 166;  // ...and below, inclusive
constexpr int kBoxPadX = 4;

constexpr char kHint[] = "TILT TO POUR - SWIPE FOR OPTIONS";
constexpr char kSandPaused[] = " - SAND PAUSED";
constexpr char kStandToStart[] = "STAND ON END TO START";
constexpr char kTurnOver[] = "TURN IT OVER TO START";
constexpr char kPausedTip[] = "PAUSED - TIP TO RUN";
constexpr char kTimeUp[] = "TIME UP - FLIP TO GO AGAIN";
static_assert(core::tinyTextOk(kHint) && core::tinyTextOk(kSandPaused) && core::tinyTextOk(kStandToStart) &&
                  core::tinyTextOk(kTurnOver) && core::tinyTextOk(kPausedTip) && core::tinyTextOk(kTimeUp) && core::tinyTextOk(kWatchTheSand),
              "tiny font");

// Resting grain shades: themeWord at these alphas; moving grains are full ink.
constexpr uint8_t kGrainRestAlpha[kGrainShades] = {220, 180, 150};

}  // namespace

bool TubeOverlay::show(DisplayManager &display, const Content &content) {
  if (content == content_) {
    return false;
  }
  content_ = content;
  redraw(display);
  return true;
}

void TubeOverlay::clear() {
  content_ = Content{};
  boxCount_ = 0;
}

void TubeOverlay::redraw(DisplayManager &display) {
  display.canvasClear();
  boxCount_ = 0;
  if (!content_.note.isEmpty()) {
    const int maxW = ui::kScreenW - 2 * ui::kMarginX;
    const String fitted = display.canvasFitTinyText(content_.note, maxW, ui::kScaleBody);
    const int width = display.canvasTinyTextWidth(fitted, ui::kScaleBody);
    drawText(display, fitted, (ui::kScreenW - width) / 2, maxW, content_.noteColor, false);
    return;
  }
  const int rightW = drawText(display, content_.right, ui::kRightX, ui::kScreenW / 2 - ui::kMarginX,
                              content_.rightColor, true);
  const int leftMaxW = ui::kRightX - ui::kMarginX - (rightW > 0 ? rightW + ui::kFieldGapPx : 0);
  drawText(display, content_.left, ui::kMarginX, leftMaxW, content_.leftColor, false);
}

// Draws text starting at x (or ending at x when alignRight), cut to maxW, and
// adds its box. Returns the drawn width, 0 for no text.
int TubeOverlay::drawText(DisplayManager &display, const String &text, int x, int maxW, uint16_t color,
                          bool alignRight) {
  if (text.isEmpty() || boxCount_ >= 3) {
    return 0;
  }
  const String fitted = display.canvasFitTinyText(text, maxW, ui::kScaleBody);
  const int width = display.canvasTinyTextWidth(fitted, ui::kScaleBody);
  const int left = alignRight ? x - width : x;
  display.canvasTinyText(fitted, left, ui::kFooterTextY, color, ui::kScaleBody);
  Box &box = boxes_[boxCount_++];
  box.left = left - kBoxPadX < 0 ? 0 : left - kBoxPadX;
  box.right = left + width - 1 + kBoxPadX >= ui::kScreenW ? ui::kScreenW - 1 : left + width - 1 + kBoxPadX;
  return width;
}

uint32_t TubeOverlay::flush(DisplayManager &display, const SandSim &sim, const SandPalette &palette) {
  sim_ = &sim;
  palette_ = palette;
  canvas_ = boxCount_ > 0 ? display.canvasPixels() : nullptr;
  stride_ = display.canvasStride();
  const uint32_t startUs = micros();
  display.flushColumnsDirect(0, kScreenHeightPx, &TubeOverlay::columnThunk, this);
  sim_ = nullptr;
  return (micros() - startUs + 500u) / 1000u;
}

void TubeOverlay::columnThunk(void *ctx, int x, int yStart, int count, uint16_t *panelPixels) {
  TubeOverlay &self = *static_cast<TubeOverlay *>(ctx);
  rasterColumn(*self.sim_, self.palette_, x, yStart, count, panelPixels);
  self.column(self.canvas_, self.stride_, x, yStart, count, panelPixels);
}

void TubeOverlay::column(const uint16_t *canvas, int stride, int x, int yStart, int count, uint16_t *out) const {
  if (canvas == nullptr) {
    return;
  }
  for (int i = 0; i < boxCount_; ++i) {
    if (x < boxes_[i].left || x > boxes_[i].right) {
      continue;
    }
    const int first = yStart > kBoxTop ? yStart : kBoxTop;
    const int last = yStart + count - 1 < kBoxBottom ? yStart + count - 1 : kBoxBottom;
    for (int y = first; y <= last; ++y) {
      out[y - yStart] = canvas[static_cast<size_t>(y) * stride + x];
    }
    return;  // boxes never overlap
  }
}

}  // namespace lab::rainstick

namespace lab::rainstick {

TubeOverlay::Content tubeFooter(const DisplayManager &display, const TubeStatus &status) {
  TubeOverlay::Content content;
  content.leftColor = content.rightColor = display.themeDim();
  if (!status.problem.isEmpty()) {
    content.note = status.problem;
    content.noteColor = display.themeFocus();
  } else if (status.imuStale) {
    content.left = String(ui::kNoMotionSensor) + kSandPaused;
    content.leftColor = display.themeFocus();
  } else if (status.timer == TimerState::Done) {
    if (status.timeUp) {
      content.note = kTimeUp;
      content.noteColor = display.themeWord();
    }
  } else if (status.timer != TimerState::Off) {
    char clock[12];
    core::formatCountdown((status.timerMs + 999u) / 1000u, clock, sizeof(clock));
    content.right = clock;
    if (status.timer == TimerState::Idle) {
      content.left = status.turnOver ? kTurnOver : kStandToStart;
    } else if (status.timer == TimerState::Paused) {
      content.left = kPausedTip;
    }
  } else if (status.hint) {
    content.left = kHint;
  }
  if (status.noSpeaker && content.note.isEmpty() && content.left.isEmpty()) {
    content.left = String(ui::kNoSpeaker) + kWatchTheSand;
    content.leftColor = display.themeFocus();
  }
  return content;
}

SandPalette tubePalette(const DisplayManager &display, bool flash) {
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  SandPalette palette;
  palette.background = DisplayManager::toPanel(flash ? display.blend(word, ui::kAlphaFaint) : display.themeBackground());
  palette.wall = DisplayManager::toPanel(dim);
  palette.peg = DisplayManager::toPanel(display.blend(dim, ui::kAlphaMid));
  palette.pegGlow[0] = DisplayManager::toPanel(word);
  palette.pegGlow[1] = DisplayManager::toPanel(display.blend(word, ui::kAlphaStrong));
  palette.pegGlow[2] = DisplayManager::toPanel(display.blend(word, ui::kAlphaMid));
  for (int shade = 0; shade < kGrainShades; ++shade) {
    palette.grainRest[shade] = DisplayManager::toPanel(display.blend(word, kGrainRestAlpha[shade]));
  }
  palette.grainMoving = DisplayManager::toPanel(word);
  palette.dam = DisplayManager::toPanel(display.blend(dim, ui::kAlphaFaint));
  return palette;
}

}  // namespace lab::rainstick
