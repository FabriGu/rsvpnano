#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/barcrawl/core/BarCrawlGame.h"
#include "lab/barcrawl/core/BarCrawlLane.h"

// Everything Bar Crawl draws with canvas text: title, HUD band, footer band,
// pause, result and error screens. The lane itself is core/BarCrawlLane.
// Text stays inside x 60..580, clear of the thumbs.
namespace lab::barcrawl {

struct TitleInfo {
  bool clockValid = false;
  String date;            // "2026-12-20" local, when the clock is valid
  uint16_t streak = 0;
  uint32_t bestMs = 0;    // 0 = none yet
  bool dailyDone = false; // today's scored run is already in
  uint32_t dayMs = 0;
  Sensitivity sensitivity = Sensitivity::Med;
  bool soundOk = true;
  const char *note = nullptr;  // one-off message (a failed save, a resting finger), in the focus colour
};

struct RulerInfo {
  bool haveTilt = false;  // false: the sensor has stopped answering
  float tiltG = 0.0f;
  Sensitivity sensitivity = Sensitivity::Med;
  bool flick = false;     // a quake flick was just recognised
};

struct HudInfo {
  uint8_t corridor = 0;   // zero-based
  uint8_t corridors = 0;
  uint32_t totalMs = 0;
  bool penaltyFlash = false;
  bool daily = false;     // false: practice
};

struct FooterInfo {
  uint32_t chargeMs = 0;
  const char *hint = "";
  bool alert = false;     // hint in the focus colour
};

struct ResultInfo {
  bool scored = false;         // this run became today's daily result
  bool newBest = false;
  bool saveFailed = false;
  bool clockValid = false;
  bool haveSessionBest = false;
  uint32_t runMs = 0;
  uint32_t bestMs = 0;         // all-time best daily
  uint32_t sessionBestMs = 0;  // best run on these corridors since boot
  uint16_t streak = 0;
  uint16_t deaths = 0;
  String date;
  const char *note = nullptr;  // one-off message (a resting finger), in the focus colour
};

// "41.2": seconds with tenths.
void formatSeconds(char *out, size_t size, uint32_t ms);

// Theme colours in panel pixel order, for core::Lane.
LanePalette lanePalette(DisplayManager &display);

// Whole-screen draws; each ends with canvasFlush().
void drawTitle(DisplayManager &display, const TitleInfo &title, const RulerInfo &ruler);
// `reason` says why the run paused itself, `note` what is blocking the tap
// (a resting finger); either may be null.
void drawPaused(DisplayManager &display, const HudInfo &hud, const char *reason, const char *note);
void drawResult(DisplayManager &display, const ResultInfo &result);
void drawNoMotionSensor(DisplayManager &display);

// The title's live ruler: repaints and flushes only its own band.
void drawTitleRuler(DisplayManager &display, const RulerInfo &ruler, bool flush);

// Band draws into the canvas; the caller flushes the band.
void drawHud(DisplayManager &display, const HudInfo &hud);
void drawFooter(DisplayManager &display, const FooterInfo &footer);

}  // namespace lab::barcrawl
