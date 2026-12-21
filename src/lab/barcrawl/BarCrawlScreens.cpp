// What each Bar Crawl screen shows, built from the mode's state. The drawing
// itself is BarCrawlView; the control side is BarCrawlMode.cpp.
#include "lab/barcrawl/BarCrawlMode.h"

#include <cmath>

#include "lab/barcrawl/BarCrawlText.h"

namespace lab::barcrawl {

namespace {

using namespace text;

constexpr uint32_t kRotateMs = 4000;  // title footer: hint and degraded notes
constexpr uint16_t kHintRuns = 3;     // the run footer teaches until this many runs

// Footer and header redraws compare these fields directly.
bool sameFooter(const FooterInfo &a, const FooterInfo &b) {
  return a.left == b.left && a.leftAccent == b.leftAccent && a.right == b.right &&
         a.note == b.note && a.meter == b.meter &&
         a.holdPermille * ui::kScreenW / 1000 == b.holdPermille * ui::kScreenW / 1000;
}

bool sameHud(const HudInfo &a, const HudInfo &b) {
  return a.totalMs / 100 == b.totalMs / 100 && a.corridor == b.corridor && a.penalty == b.penalty;
}

}  // namespace

void BarCrawlMode::render(Host &host, bool full) {
  DisplayManager &display = host.display();
  const uint32_t now = lastNowMs_;
  const FooterInfo footer = footerInfo(now);
  if (!full && (screen_ == Screen::Title || screen_ == Screen::Result ||
                screen_ == Screen::Paused)) {
    // A frame: the ruler band, and the footer band when it changed (on Paused,
    // a note expiring).
    if (screen_ == Screen::Title) {
      drawTitleRuler(display, rulerInfo(now));
    }
    if (!sameFooter(footer, lastFooter_)) {
      lastFooter_ = footer;
      drawFooter(display, footer);
    }
    return;
  }
  if (screen_ != Screen::Run) {
    lastFooter_ = footer;
  }
  switch (screen_) {
    case Screen::NoImu:
      drawNoMotionSensor(display);
      break;
    case Screen::Title:
      drawTitle(display, titleInfo(), rulerInfo(now), footer);
      break;
    case Screen::Options:
      menu_.render(display);
      break;
    case Screen::Run:
      drawRunFrame(display, now, full);
      break;
    case Screen::Paused: {
      // The frozen lane, dimmed, under the pause header.
      PauseInfo pause;
      pause.totalMs = game_.totalMs();
      pause.reason = pauseReason_ != nullptr ? pauseReason_ : (plan_.scored ? kReasonDnf : nullptr);
      pause.reasonAccent = pauseReason_ == kReasonSensor;
      drawPausedChrome(display, pause, footer);
      flushLane(display, lane_, game_, lanePalette(display, true), now, ghost_);
      break;
    }
    case Screen::Result:
      drawResult(display, result_, footer);
      break;
  }
}

bool BarCrawlMode::titleDone() const {
  return titleDay_ != kNoDay && !dailyAvailable(daily_, titleDay_);
}

TitleInfo BarCrawlMode::titleInfo() const {
  TitleInfo info;
  info.firstRunFree = runs_ == 0 && daily_.day == kNoDay;
  if (titleDay_ == kNoDay) {
    return info;
  }
  info.weekday = weekdayName(titleDay_);
  info.twist = twistName(twistForDay(titleDay_));
  info.parMs = dayPar_;
  // Done and DNF only for today itself: a stored day ahead of today (a zone
  // corrected west) has other corridors and another par, so it shows the
  // streak-and-best row; the footer still says practice.
  info.status = dnfToday(daily_, titleDay_)      ? DailyStatus::Dnf
                : scoredToday(daily_, titleDay_) ? DailyStatus::Done
                                                 : DailyStatus::Open;
  info.streak = currentStreak(daily_, titleDay_);
  info.haveBest = daily_.bestVsParMs != kNoBest;
  info.bestVsParMs = daily_.bestVsParMs;
  info.dayMs = daily_.dayMs;
  return info;
}

RulerInfo BarCrawlMode::rulerInfo(uint32_t nowMs) const {
  RulerInfo info;
  info.haveTilt = !motionStale(nowMs);
  info.tiltG = tiltG_;
  info.fullG = tiltFullG(sensitivity_);
  return info;
}

FooterInfo BarCrawlMode::footerInfo(uint32_t nowMs) const {
  FooterInfo info;
  if (note_ != nullptr && static_cast<int32_t>(nowMs - noteUntilMs_) < 0) {
    info.note = note_;
    info.noteProblem = noteProblem_;
  }
  if (screen_ == Screen::Title) {
    // The hint, then each degraded state, every kRotateMs, silently.
    const char *rotation[3] = {titleDone() ? kHintPractice : kHintStart, nullptr, nullptr};
    uint32_t count = 1;
    if (!soundOk_) {
      rotation[count++] = kNoteNoSpeaker;
    }
    if (titleDay_ == kNoDay) {
      rotation[count++] = kNoteNoClock;
    }
    const uint32_t pick = (nowMs / kRotateMs) % count;
    info.left = rotation[pick];
    info.leftAccent = pick > 0;
  } else if (screen_ == Screen::Result) {
    info.left = kHintAgain;
    info.right = marks_;
    if (motionStale(nowMs)) {
      // The gate is fed NaN and can never fire: say why, not "tilt".
      info.left = kNoteSensorStale;
      info.leftAccent = true;
      info.right = nullptr;
    } else if (!gate_.armed() && std::fabs(tiltG_) >= kTiltDeadG) {
      // Still tilted from the finish: the gate wants a level bar first.
      info.left = kNoteLevelFirst;
    }
  } else if (screen_ == Screen::Run) {
    if (runs_ < kHintRuns && game_.corridorIndex() <= 1) {
      info.left = game_.corridorIndex() == 0 ? kHintPoke : kHintLava;
    }
  } else if (screen_ == Screen::Paused) {
    info.left = kHintPaused;
  }
  info.meter = (screen_ == Screen::Title || screen_ == Screen::Result) && !motionStale(nowMs);
  info.holdPermille = info.meter ? gate_.progressPermille() : 0;
  return info;
}

HudInfo BarCrawlMode::hudInfo(uint32_t nowMs) const {
  HudInfo info;
  info.corridor = game_.corridorIndex();
  info.corridors = game_.corridorsInRun();
  info.totalMs = game_.totalMs();
  info.penalty = static_cast<int32_t>(nowMs - penaltyUntilMs_) < 0;
  info.daily = plan_.scored;
  return info;
}

void BarCrawlMode::drawRunFrame(DisplayManager &display, uint32_t nowMs, bool full) {
  const HudInfo hud = hudInfo(nowMs);
  const FooterInfo footer = footerInfo(nowMs);
  if (full) {
    palette_ = lanePalette(display, false);
    drawRunChrome(display, hud, footer);
  } else {
    if (!sameHud(hud, lastHud_)) {
      drawRunHeader(display, hud);
    }
    if (!sameFooter(footer, lastFooter_)) {
      drawFooter(display, footer);
    }
  }
  lastHud_ = hud;
  lastFooter_ = footer;
  flushLane(display, lane_, game_, palette_, nowMs, ghost_);
}

}  // namespace lab::barcrawl
