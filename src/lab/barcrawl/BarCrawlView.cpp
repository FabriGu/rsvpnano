#include "lab/barcrawl/BarCrawlView.h"

#include <cstdio>
#include <cstdlib>

#include "lab/core/LabFormat.h"
#include "lab/ui/LabText.h"

namespace lab::barcrawl {

namespace {

using namespace lab::ui;

// The lane band: full-bleed, between the header and footer slots.
constexpr int kLaneTop = 30;
constexpr int kLaneBottom = kLaneTop + kLaneRows;  // 142
static_assert(kLaneTop >= kHeaderBottom && kLaneBottom <= kFooterTop, "lane between the slots");

// Text inside the thumb inset.
constexpr int kTextLeft = kThumbInsetX;
constexpr int kTextRight = kScreenW - kThumbInsetX;  // 580
constexpr int kFieldGapPx = 18;   // between a left and a right field on one row
constexpr int kPenaltyGapPx = 12; // "+3" after the run clock

// Title rows.
constexpr int kTitleNameY = kHeaderTextY;
constexpr int kRulerTop = 40;
constexpr int kRulerBottom = 68;
constexpr int kRulerLineY = 54;
constexpr int kRulerStaleY = bodyRowY(1);  // 52
constexpr int kRulerLeft = 76;
constexpr int kRulerRight = 564;
constexpr float kRulerEndG = 0.6f;         // tilt at either end of the ruler
constexpr int kDayRowY = bodyRowY(2);      // 74
constexpr int kStatusRowY = bodyRowY(3);   // 96
constexpr int kHintRowY = bodyRowY(4);     // 118

// Result body: the hero number sits centred in y 26..112, above the stats row.
constexpr int kHeroTop = kBodyTop;
constexpr int kHeroBottom = 112;
constexpr int kStatsRowY = bodyRowY(4);    // 118
constexpr uint8_t kHeroSerifPct = 100;

// The hold meter under the footer text.
constexpr int kMeterY = 170;
constexpr int kMeterH = 2;

constexpr char kStaleSensor[] = "NO MOTION DATA - SENSOR STOPPED ANSWERING";
constexpr char kNoClockStatus[] = "LAB > SET CLOCK FOR THE DAILY";
constexpr char kNoClockFace[] = "RANDOM PRACTICE";
constexpr char kFirstRunHint[] = "FIRST RUN IS PRACTICE";
constexpr char kOptionsHint[] = "SWIPE UP OR DOWN FOR OPTIONS";
constexpr char kNoImuDetail[] = "BAR CRAWL STEERS BY TILTING THE BAR";
static_assert(core::tinyTextOk(kStaleSensor), "tiny font");
static_assert(core::tinyTextOk(kNoClockStatus), "tiny font");
static_assert(core::tinyTextOk(kNoImuDetail), "tiny font");

// "21.3" / "+2.1" / "-0.4".
void seconds(uint32_t ms, char *out, size_t size) { core::formatSeconds(ms, out, size); }
void signedSeconds(int32_t ms, char *out, size_t size) {
  out[0] = ms < 0 ? '-' : '+';
  core::formatSeconds(static_cast<uint32_t>(std::abs(ms)), out + 1, size - 1);
}

// A header or footer row inside the thumb inset: left text, right text ending
// at x 580. The caller clears the band.
void slotRow(DisplayManager &d, int y, const char *left, uint16_t leftColor, const char *right,
             uint16_t rightColor) {
  int rightW = 0;
  if (right != nullptr && right[0] != '\0') {
    rightW = d.canvasTinyTextWidth(right, kScaleBody);
    textRight(d, right, kTextRight, y, rightColor);
  }
  if (left != nullptr && left[0] != '\0') {
    text(d, left, kTextLeft, y, leftColor, kScaleBody,
         kTextRight - kTextLeft - (rightW > 0 ? rightW + kFieldGapPx : 0));
  }
}

void clearHeader(DisplayManager &d) {
  d.canvasFillRect(0, 0, kScreenW, kHeaderBottom, d.themeBackground());
}

void paintFooter(DisplayManager &d, const FooterInfo &footer) {
  if (footer.note != nullptr) {
    footerNote(d, footer.note, footer.noteProblem);
  } else {
    d.canvasFillRect(0, kFooterTop, kScreenW, kScreenH - kFooterTop, d.themeBackground());
    slotRow(d, kFooterTextY, footer.left, footer.leftAccent ? d.themeFocus() : d.themeDim(),
            footer.right, d.themeDim());
  }
  if (footer.meter) {
    meter(d, 0, kMeterY, kScreenW, kMeterH, static_cast<float>(footer.holdPermille) / 1000.0f,
          d.themeFocus());
  }
}

void paintRuler(DisplayManager &d, const RulerInfo &ruler) {
  d.canvasFillRect(0, kRulerTop, kScreenW, kRulerBottom - kRulerTop, d.themeBackground());
  if (!ruler.haveTilt) {
    // Never a frozen dot: that looks exactly like a bar lying flat.
    textCentered(d, kStaleSensor, kRulerStaleY, d.themeFocus(), kScaleBody, kTextLeft);
    return;
  }
  // Ticks: the dead zone and full speed for the chosen sensitivity (the centre
  // tick is the ruler's own).
  const float ticks[] = {kTiltDeadG, ruler.fullG};
  tiltRuler(d, kRulerLeft, kRulerRight, kRulerLineY, ticks, 2, kRulerEndG, ruler.tiltG, true);
}

void paintRunHeader(DisplayManager &d, const HudInfo &hud) {
  clearHeader(d);
  char count[8];
  std::snprintf(count, sizeof(count), "%u/%u", static_cast<unsigned>(hud.corridor) + 1,
                static_cast<unsigned>(hud.corridors));
  slotRow(d, kHeaderTextY, count, d.themeWord(), hud.daily ? "DAILY" : "PRACTICE", d.themeDim());

  char clock[16];
  seconds(hud.totalMs, clock, sizeof(clock));
  const int clockW = d.canvasTinyTextWidth(clock, kScaleBody);
  const int clockX = (kScreenW - clockW) / 2;
  d.canvasTinyText(clock, clockX, kHeaderTextY, d.themeWord(), kScaleBody);
  if (hud.penalty) {
    char penalty[8];
    std::snprintf(penalty, sizeof(penalty), "+%lu", static_cast<unsigned long>(kDeathPenaltyMs / 1000));
    d.canvasTinyText(penalty, clockX + clockW + kPenaltyGapPx, kHeaderTextY, d.themeFocus(),
                     kScaleBody);
  }
}

// The rows next to the lane belong to no band helper: clear them so a full
// repaint never leaves stale pixels there.
void clearLaneGaps(DisplayManager &d) {
  d.canvasFillRect(0, kHeaderBottom, kScreenW, kLaneTop - kHeaderBottom, d.themeBackground());
  d.canvasFillRect(0, kLaneBottom, kScreenW, kFooterTop - kLaneBottom, d.themeBackground());
}

void flushChrome(DisplayManager &d) {
  d.canvasFlushBand(0, kLaneTop);
  d.canvasFlushBand(kLaneBottom, kScreenH);
}

}  // namespace

LanePalette lanePalette(DisplayManager &display, bool dimmed) {
  auto panel = [&](uint16_t rgb565) {
    return DisplayManager::toPanel(dimmed ? display.blend(rgb565, kAlphaMid) : rgb565);
  };
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  const uint16_t focus = display.themeFocus();
  LanePalette palette;
  palette.background = DisplayManager::toPanel(display.themeBackground());
  palette.hero = panel(word);
  palette.walker = panel(focus);
  palette.lava = panel(focus);
  palette.ember = panel(dim);
  palette.boulder = panel(word);
  palette.gate = panel(word);
  palette.collapse = panel(dim);
  palette.ghost = panel(display.blend(dim, kAlphaMid));
  palette.bright = panel(word);
  return palette;
}

void flushLane(DisplayManager &display, Lane &lane, const Game &game, const LanePalette &palette,
               uint32_t animMs, const GhostTrack *ghost) {
  float ghostX = 0.0f;
  const bool ghostVisible =
      ghost != nullptr && ghost->lookup(game.playMs(), game.corridorIndex(), ghostX);
  lane.prepare(game, palette, animMs, ghostVisible, ghostX);
  auto column = [](void *ctx, int x, int, int count, uint16_t *pixels) {
    static_cast<const Lane *>(ctx)->column(x, count, pixels);
  };
  display.flushColumnsDirect(kLaneTop, kLaneBottom, column, &lane);
}

void drawTitleRuler(DisplayManager &display, const RulerInfo &ruler) {
  paintRuler(display, ruler);
  display.canvasFlushBand(kRulerTop, kRulerBottom);
}

void drawTitle(DisplayManager &display, const TitleInfo &title, const RulerInfo &ruler,
               const FooterInfo &footer) {
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  char line[64];
  char a[16];
  char b[16];

  display.canvasClear();
  textCentered(display, "BAR CRAWL", kTitleNameY, word, kScaleDisplay, kTextLeft);
  paintRuler(display, ruler);

  if (title.status == DailyStatus::NoClock) {
    textCentered(display, kNoClockFace, kDayRowY, word, kScaleBody, kTextLeft);
    textCentered(display, kNoClockStatus, kStatusRowY, dim, kScaleBody, kTextLeft);
  } else {
    if (title.parMs > 0) {
      seconds(title.parMs, a, sizeof(a));
      std::snprintf(line, sizeof(line), "%s - %s  PAR %s S", title.weekday, title.twist, a);
    } else {
      std::snprintf(line, sizeof(line), "%s - %s", title.weekday, title.twist);
    }
    textCentered(display, line, kDayRowY, word, kScaleBody, kTextLeft);

    const unsigned streak = title.streak;
    if (title.status == DailyStatus::Dnf) {
      std::snprintf(line, sizeof(line), "TODAY DNF  STREAK %u", streak);
    } else if (title.status == DailyStatus::Done) {
      seconds(title.dayMs, a, sizeof(a));
      if (title.parMs > 0) {
        signedSeconds(static_cast<int32_t>(title.dayMs) - static_cast<int32_t>(title.parMs), b,
                      sizeof(b));
        std::snprintf(line, sizeof(line), "TODAY %s S (%s)  STREAK %u", a, b, streak);
      } else {
        std::snprintf(line, sizeof(line), "TODAY %s S  STREAK %u", a, streak);
      }
    } else if (title.haveBest) {
      signedSeconds(title.bestVsParMs, b, sizeof(b));
      std::snprintf(line, sizeof(line), "STREAK %u  BEST %s S VS PAR", streak, b);
    } else {
      std::snprintf(line, sizeof(line), "STREAK %u  NO BEST YET", streak);
    }
    textCentered(display, line, kStatusRowY, word, kScaleBody, kTextLeft);
  }
  textCentered(display, title.firstRunFree ? kFirstRunHint : kOptionsHint, kHintRowY, dim,
               kScaleBody, kTextLeft);
  paintFooter(display, footer);
  display.canvasFlush();
}

void drawRunHeader(DisplayManager &display, const HudInfo &hud) {
  paintRunHeader(display, hud);
  display.canvasFlushBand(0, kHeaderBottom);
}

void drawFooter(DisplayManager &display, const FooterInfo &footer) {
  paintFooter(display, footer);
  display.canvasFlushBand(kFooterTop, kScreenH);
}

void drawRunChrome(DisplayManager &display, const HudInfo &hud, const FooterInfo &footer) {
  paintRunHeader(display, hud);
  clearLaneGaps(display);
  paintFooter(display, footer);
  flushChrome(display);
}

void drawPausedChrome(DisplayManager &display, const PauseInfo &pause, const FooterInfo &footer) {
  clearHeader(display);
  char clock[16];
  char left[32];
  seconds(pause.totalMs, clock, sizeof(clock));
  std::snprintf(left, sizeof(left), "PAUSED  %s", clock);
  slotRow(display, kHeaderTextY, left, display.themeWord(), pause.reason,
          pause.reasonAccent ? display.themeFocus() : display.themeDim());
  clearLaneGaps(display);
  paintFooter(display, footer);
  flushChrome(display);
}

void drawResult(DisplayManager &display, const ResultInfo &result, const FooterInfo &footer) {
  char line[64];
  char a[16];
  char b[16];
  char c[16];
  display.canvasClear();

  // Header: what was played, and NEW BEST or the battery, as renderMenu shows it.
  if (result.daily) {
    core::formatDate(result.day, a, sizeof(a));
    std::snprintf(line, sizeof(line), "DAILY %s", a);
  } else {
    std::snprintf(line, sizeof(line), "PRACTICE");
  }
  if (result.newBest) {
    slotRow(display, kHeaderTextY, line, display.themeDim(), "NEW BEST", display.themeFocus());
  } else {
    slotRow(display, kHeaderTextY, line, display.themeDim(), display.batteryLabel().c_str(),
            display.themeFooter());
  }

  // The run time as the one hero number.
  seconds(result.runMs, a, sizeof(a));
  const int heroW = display.canvasSerifTextWidth(a, kHeroSerifPct);
  const int heroH = display.canvasSerifLineHeight(kHeroSerifPct);
  const int heroY = kHeroTop + (heroH < kHeroBottom - kHeroTop ? (kHeroBottom - kHeroTop - heroH) / 2 : 0);
  display.canvasSerifText(a, (kScreenW - heroW) / 2, heroY, display.themeWord(), kHeroSerifPct);

  // Stats: par and the gap to it, then the streak (scored) or the session best.
  line[0] = '\0';
  int used = 0;
  if (result.parMs > 0) {
    seconds(result.parMs, a, sizeof(a));
    signedSeconds(static_cast<int32_t>(result.runMs) - static_cast<int32_t>(result.parMs), b,
                  sizeof(b));
    used = std::snprintf(line, sizeof(line), "PAR %s  %s S", a, b);
  }
  const char *sep = used > 0 ? "  " : "";
  if (result.scored) {
    std::snprintf(line + used, sizeof(line) - used, "%sSTREAK %u", sep,
                  static_cast<unsigned>(result.streak));
  } else if (result.haveSessionBest) {
    seconds(result.sessionBestMs, c, sizeof(c));
    std::snprintf(line + used, sizeof(line) - used, "%sSESSION BEST %s", sep, c);
  }
  textCentered(display, line, kStatsRowY, display.themeDim(), kScaleBody, kTextLeft);

  paintFooter(display, footer);
  display.canvasFlush();
}

void drawNoMotionSensor(DisplayManager &display) {
  notice(display, kNoMotionSensor, kNoImuDetail, kBackToLab, true);
  display.canvasFlush();
}

}  // namespace lab::barcrawl
