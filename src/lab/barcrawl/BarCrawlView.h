#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/barcrawl/core/BarCrawlGame.h"
#include "lab/barcrawl/core/BarCrawlGhost.h"
#include "lab/barcrawl/core/BarCrawlLane.h"
#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/ui/LabUi.h"

// Everything Bar Crawl draws with canvas text, on the Lab grid
// (docs/lab-style.md): title, run and pause chrome, result, the fatal notice.
// The lane itself is core/BarCrawlLane. Text stays inside the thumb inset
// (x 60..580); lane graphics are full-bleed.
namespace lab::barcrawl {

// The title's sensor ruler: the live tilt, or a stale-sensor message.
struct RulerInfo {
  bool haveTilt = false;
  float tiltG = 0.0f;
  float fullG = 0.0f;  // full speed for the current sensitivity
};

enum class DailyStatus : uint8_t { NoClock, Open, Done, Dnf };

struct TitleInfo {
  const char *weekday = "";   // "TUE"
  const char *twist = "";     // "FAST COLLAPSE"
  uint32_t parMs = 0;         // 0 = no par
  DailyStatus status = DailyStatus::NoClock;
  uint16_t streak = 0;
  int32_t bestVsParMs = 0;
  bool haveBest = false;
  uint32_t dayMs = 0;         // today's scored time (Done)
  bool firstRunFree = false;
};

// One footer band. note (centred, kNoteMs or kProblemNoteMs) replaces the
// left/right text; the hold meter at y 170 is drawn under either.
struct FooterInfo {
  const char *left = nullptr;
  bool leftAccent = false;
  const char *right = nullptr;  // dim: the result's corridor marks
  const char *note = nullptr;
  bool noteProblem = false;
  bool meter = false;
  uint16_t holdPermille = 0;
};

struct HudInfo {
  uint8_t corridor = 0;   // zero-based
  uint8_t corridors = 0;
  uint32_t totalMs = 0;
  bool penalty = false;   // "+3" next to the clock
  bool daily = false;
};

struct PauseInfo {
  uint32_t totalMs = 0;
  const char *reason = nullptr;  // header right
  bool reasonAccent = false;
};

struct ResultInfo {
  bool daily = false;        // header "DAILY <date>", else "PRACTICE"
  int32_t day = 0;
  bool newBest = false;
  bool scored = false;
  uint32_t runMs = 0;
  uint32_t parMs = 0;        // 0 = no par
  bool haveSessionBest = false;
  uint32_t sessionBestMs = 0;
  uint16_t streak = 0;
};

// Theme colours in panel pixel order, for core::Lane. dimmed: every colour but
// the background at kAlphaMid (the frozen lane behind the pause header).
LanePalette lanePalette(DisplayManager &display, bool dimmed);

// Whole screens; each ends with canvasFlush().
void drawTitle(DisplayManager &display, const TitleInfo &title, const RulerInfo &ruler,
               const FooterInfo &footer);
void drawResult(DisplayManager &display, const ResultInfo &result, const FooterInfo &footer);
void drawNoMotionSensor(DisplayManager &display);

// The run and pause chrome around the lane: header, footer and the gaps next
// to the lane, flushed as two bands. The caller flushes the lane.
void drawRunChrome(DisplayManager &display, const HudInfo &hud, const FooterInfo &footer);
void drawPausedChrome(DisplayManager &display, const PauseInfo &pause, const FooterInfo &footer);

// Builds the lane from the game and flushes it column by column (no frame
// buffer). ghost: the session track to race, or nullptr.
void flushLane(DisplayManager &display, Lane &lane, const Game &game, const LanePalette &palette,
               uint32_t animMs, const GhostTrack *ghost);

// Bands; each flushes only itself.
void drawTitleRuler(DisplayManager &display, const RulerInfo &ruler);
void drawRunHeader(DisplayManager &display, const HudInfo &hud);
void drawFooter(DisplayManager &display, const FooterInfo &footer);

}  // namespace lab::barcrawl
