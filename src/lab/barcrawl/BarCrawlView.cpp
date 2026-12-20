#include "lab/barcrawl/BarCrawlView.h"

#include <cstdio>

#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/core/MotionMath.h"

namespace lab::barcrawl {

namespace {

constexpr int kTextScale = 2;     // 10 x 14 px glyphs, 12 px advance, 53 per line
constexpr int kTitleScale = 4;
constexpr int kResultScale = 3;
constexpr int kMarginX = 60;      // thumb zone inset

// Title rows.
constexpr int kTitleNameY = 6;
constexpr int kRulerTop = 40;
constexpr int kRulerBottom = 68;
constexpr int kRulerLineY = 54;
constexpr int kRulerLeft = 76;
constexpr int kRulerRight = 564;
constexpr int kRulerDotPx = 12;
constexpr float kRulerFullG = 0.6f;  // tilt at the end of the ruler
constexpr int kTitleDailyY = 76;
constexpr int kTitleHintY = 98;
constexpr int kTitleSensY = 120;
constexpr int kTitleStartY = 146;

// Footer.
constexpr int kMeterLabelW = 72;
constexpr int kMeterW = 100;
constexpr int kMeterH = 10;
constexpr int kMeterGap = 16;

const char *sensitivityName(Sensitivity sensitivity) {
  switch (sensitivity) {
    case Sensitivity::Low:
      return "LOW";
    case Sensitivity::Med:
      return "MED";
    case Sensitivity::High:
      return "HIGH";
  }
  return "MED";
}

void centered(DisplayManager &display, const char *text, int y, uint16_t color, int scale) {
  display.canvasTinyTextCentered(text, y, color, scale);
}

void rightAligned(DisplayManager &display, const char *text, int rightX, int y, uint16_t color) {
  display.canvasTinyText(text, rightX - display.canvasTinyTextWidth(text, kTextScale), y, color,
                         kTextScale);
}

void paintRuler(DisplayManager &display, const RulerInfo &ruler) {
  const uint16_t dim = display.themeDim();
  const int width = display.canvasWidth();
  display.canvasFillRect(0, kRulerTop, width, kRulerBottom - kRulerTop, display.themeBackground());
  if (!ruler.haveTilt) {
    // Never a frozen dot: that looks exactly like a bar lying flat.
    centered(display, "NO MOTION DATA - SENSOR STOPPED ANSWERING", kRulerLineY - 7,
             display.themeFocus(), kTextScale);
    return;
  }
  const int center = (kRulerLeft + kRulerRight) / 2;
  const int half = (kRulerRight - kRulerLeft) / 2;
  display.canvasFillRect(kRulerLeft, kRulerLineY, kRulerRight - kRulerLeft, 1, dim);
  // Ticks: centre, the dead zone, and full speed for the chosen sensitivity.
  const float marksG[] = {0.0f, kTiltDeadG, tiltFullG(ruler.sensitivity)};
  const int marksHalfH[] = {10, 3, 7};
  for (int i = 0; i < 3; ++i) {
    const int offset = static_cast<int>(marksG[i] / kRulerFullG * static_cast<float>(half));
    display.canvasFillRect(center + offset, kRulerLineY - marksHalfH[i], 1, marksHalfH[i] * 2 + 1, dim);
    display.canvasFillRect(center - offset, kRulerLineY - marksHalfH[i], 1, marksHalfH[i] * 2 + 1, dim);
  }
  const float position = core::clampf(ruler.tiltG / kRulerFullG, -1.0f, 1.0f);
  const int dotX = center + static_cast<int>(position * static_cast<float>(half));
  display.canvasFillRect(dotX - kRulerDotPx / 2, kRulerLineY - kRulerDotPx / 2, kRulerDotPx,
                         kRulerDotPx, display.themeFocus());
  if (ruler.flick) {
    // The flick check: a recognised up-down flick brackets the whole ruler.
    display.canvasFillRect(kRulerLeft - 8, kRulerTop + 2, 3, kRulerBottom - kRulerTop - 4,
                           display.themeWord());
    display.canvasFillRect(kRulerRight + 5, kRulerTop + 2, 3, kRulerBottom - kRulerTop - 4,
                           display.themeWord());
  }
}

}  // namespace

void formatSeconds(char *out, size_t size, uint32_t ms) {
  std::snprintf(out, size, "%lu.%lu", static_cast<unsigned long>(ms / 1000),
                static_cast<unsigned long>((ms % 1000) / 100));
}

LanePalette lanePalette(DisplayManager &display) {
  LanePalette palette;
  palette.background = DisplayManager::toPanel(display.themeBackground());
  palette.hero = DisplayManager::toPanel(display.themeWord());
  palette.walker = DisplayManager::toPanel(display.themeFocus());
  palette.lava = DisplayManager::toPanel(display.themeFocus());
  palette.ember = DisplayManager::toPanel(display.themeDim());
  palette.boulder = DisplayManager::toPanel(display.themeDim());
  palette.gate = DisplayManager::toPanel(display.themeWord());
  palette.collapse = DisplayManager::toPanel(display.themeDim());
  palette.ghost = DisplayManager::toPanel(display.blend(display.themeDim(), 170));
  palette.bright = DisplayManager::toPanel(display.themeWord());
  palette.flash = DisplayManager::toPanel(display.blend(display.themeWord(), 70));
  return palette;
}

void drawTitleRuler(DisplayManager &display, const RulerInfo &ruler, bool flush) {
  paintRuler(display, ruler);
  if (flush) {
    display.canvasFlushBand(kRulerTop, kRulerBottom);
  }
}

void drawTitle(DisplayManager &display, const TitleInfo &title, const RulerInfo &ruler) {
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  const uint16_t focus = display.themeFocus();
  char line[80];
  char seconds[16];

  display.canvasClear();
  centered(display, "BAR CRAWL", kTitleNameY, word, kTitleScale);
  paintRuler(display, ruler);

  if (title.clockValid) {
    if (title.bestMs > 0) {
      formatSeconds(seconds, sizeof(seconds), title.bestMs);
    } else {
      std::snprintf(seconds, sizeof(seconds), "--");
    }
    std::snprintf(line, sizeof(line), "DAILY %s  STREAK %u  BEST %s", title.date.c_str(),
                  static_cast<unsigned>(title.streak), seconds);
    centered(display, line, kTitleDailyY, word, kTextScale);
  } else {
    centered(display, "DAILY NEEDS CLOCK - LAB > SET CLOCK", kTitleDailyY, focus, kTextScale);
  }

  centered(display, "TILT TO RUN - TAP TO POKE - FLICK FOR QUAKE", kTitleHintY, dim, kTextScale);

  if (title.note != nullptr) {
    centered(display, title.note, kTitleSensY, focus, kTextScale);
  } else {
    std::snprintf(line, sizeof(line), "SENS %s - SWIPE UP OR DOWN%s",
                  sensitivityName(title.sensitivity), title.soundOk ? "" : " - NO SPEAKER");
    centered(display, line, kTitleSensY, dim, kTextScale);
  }

  if (!title.clockValid) {
    centered(display, "TAP FOR A PRACTICE RUN", kTitleStartY, word, kTextScale);
  } else if (title.dailyDone) {
    formatSeconds(seconds, sizeof(seconds), title.dayMs);
    std::snprintf(line, sizeof(line), "TODAY %s S - TAP TO PRACTICE IT AGAIN", seconds);
    centered(display, line, kTitleStartY, word, kTextScale);
  } else {
    centered(display, "TAP TO START TODAY'S RUN", kTitleStartY, word, kTextScale);
  }
  display.canvasFlush();
}

void drawHud(DisplayManager &display, const HudInfo &hud) {
  const int width = display.canvasWidth();
  const int y = kHudTop + 2;
  char text[24];
  display.canvasFillRect(0, kHudTop, width, kHudBottom - kHudTop, display.themeBackground());

  std::snprintf(text, sizeof(text), "%u/%u", static_cast<unsigned>(hud.corridor) + 1,
                static_cast<unsigned>(hud.corridors));
  display.canvasTinyText(text, kMarginX, y, display.themeWord(), kTextScale);

  formatSeconds(text, sizeof(text), hud.totalMs);
  const int clockW = display.canvasTinyTextWidth(text, kTextScale);
  const int clockX = (width - clockW) / 2;
  display.canvasTinyText(text, clockX, y, display.themeWord(), kTextScale);
  if (hud.penaltyFlash) {
    std::snprintf(text, sizeof(text), "+%lu",
                  static_cast<unsigned long>(kDeathPenaltyMs / 1000));
    display.canvasTinyText(text, clockX + clockW + 12, y, display.themeFocus(), kTextScale);
  }

  rightAligned(display, hud.daily ? "DAILY" : "PRACTICE", width - kMarginX, y, display.themeDim());
}

void drawFooter(DisplayManager &display, const FooterInfo &footer) {
  const int width = display.canvasWidth();
  const int textY = kFooterTop + 3;
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  display.canvasFillRect(0, kFooterTop, width, kFooterBottom - kFooterTop, display.themeBackground());

  // Quake meter: an outline that fills over kQuakeRechargeMs. Full is also
  // marked by shape (end caps), not only by brightness.
  const bool ready = footer.chargeMs >= kQuakeRechargeMs;
  const int meterX = kMarginX + kMeterLabelW;
  const int meterY = kFooterTop + (kFooterBottom - kFooterTop - kMeterH) / 2;
  display.canvasTinyText("QUAKE", kMarginX, textY, ready ? word : dim, kTextScale);
  display.canvasFillRect(meterX, meterY, kMeterW, 1, dim);
  display.canvasFillRect(meterX, meterY + kMeterH - 1, kMeterW, 1, dim);
  display.canvasFillRect(meterX, meterY, 1, kMeterH, dim);
  display.canvasFillRect(meterX + kMeterW - 1, meterY, 1, kMeterH, dim);
  const uint32_t charge = footer.chargeMs > kQuakeRechargeMs ? kQuakeRechargeMs : footer.chargeMs;
  const int fill = static_cast<int>(static_cast<uint32_t>(kMeterW - 4) * charge / kQuakeRechargeMs);
  display.canvasFillRect(meterX + 2, meterY + 2, fill, kMeterH - 4, ready ? word : dim);
  if (ready) {
    display.canvasFillRect(meterX - 4, meterY - 2, 2, kMeterH + 4, word);
    display.canvasFillRect(meterX + kMeterW + 2, meterY - 2, 2, kMeterH + 4, word);
  }

  if (footer.hint != nullptr && footer.hint[0] != '\0') {
    display.canvasTinyText(footer.hint, meterX + kMeterW + kMeterGap, textY,
                           footer.alert ? display.themeFocus() : dim, kTextScale);
  }
}

void drawPaused(DisplayManager &display, const HudInfo &hud, const char *reason, const char *note) {
  display.canvasClear();
  drawHud(display, hud);
  centered(display, "PAUSED - TAP TO RESUME - BOOT TO QUIT", 70, display.themeWord(), kTextScale);
  if (reason != nullptr && reason[0] != '\0') {
    centered(display, reason, 98, display.themeFocus(), kTextScale);
  }
  if (note != nullptr && note[0] != '\0') {
    centered(display, note, 124, display.themeFocus(), kTextScale);
  }
  display.canvasFlush();
}

void drawResult(DisplayManager &display, const ResultInfo &result) {
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  const uint16_t focus = display.themeFocus();
  char line[80];
  char run[16];
  char best[16];
  formatSeconds(run, sizeof(run), result.runMs);

  display.canvasClear();
  if (result.scored) {
    formatSeconds(best, sizeof(best), result.bestMs);
    std::snprintf(line, sizeof(line), "RUN %s S  BEST %s  STREAK %u", run, best,
                  static_cast<unsigned>(result.streak));
  } else if (result.haveSessionBest) {
    formatSeconds(best, sizeof(best), result.sessionBestMs);
    std::snprintf(line, sizeof(line), "PRACTICE %s S  SESSION BEST %s", run, best);
  } else {
    std::snprintf(line, sizeof(line), "PRACTICE %s S", run);
  }
  const int scale =
      display.canvasTinyTextWidth(line, kResultScale) <= display.canvasWidth() - 2 * 20 ? kResultScale
                                                                                       : kTextScale;
  centered(display, line, 28, word, scale);

  if (result.deaths == 0) {
    centered(display, "NO DEATHS", 72, dim, kTextScale);
  } else {
    std::snprintf(line, sizeof(line), "DEATHS %u (+%lu S)", static_cast<unsigned>(result.deaths),
                  static_cast<unsigned long>(result.deaths * (kDeathPenaltyMs / 1000)));
    centered(display, line, 72, dim, kTextScale);
  }

  if (result.saveFailed) {
    // Shown, not swallowed: the streak on the title would otherwise just be wrong tomorrow.
    centered(display, "COULD NOT SAVE THIS RESULT (STORAGE ERROR)", 96, focus, kTextScale);
  } else if (result.scored) {
    std::snprintf(line, sizeof(line), "%sDAILY %s SCORED", result.newBest ? "NEW BEST - " : "",
                  result.date.c_str());
    centered(display, line, 96, word, kTextScale);
  } else if (result.clockValid) {
    centered(display, "PRACTICE - TODAY'S DAILY IS ALREADY SCORED", 96, dim, kTextScale);
  } else {
    centered(display, "DAILY NEEDS CLOCK - LAB > SET CLOCK", 96, focus, kTextScale);
  }

  if (result.note != nullptr && result.note[0] != '\0') {
    centered(display, result.note, 118, focus, kTextScale);
  }
  centered(display, "TAP TO RUN AGAIN - BOOT FOR LAB LIST", 140, dim, kTextScale);
  display.canvasFlush();
}

void drawNoMotionSensor(DisplayManager &display) {
  display.canvasClear();
  centered(display, "NEEDS MOTION SENSOR", 52, display.themeFocus(), kResultScale);
  centered(display, "NO IMU ANSWERED - TAP TO GO BACK", 108, display.themeDim(), kTextScale);
  display.canvasFlush();
}

}  // namespace lab::barcrawl
