#pragma once

#include <Arduino.h>

#include "lab/LabListMenu.h"
#include "lab/LabMode.h"
#include "lab/barcrawl/BarCrawlView.h"
#include "lab/barcrawl/core/BarCrawlBot.h"
#include "lab/barcrawl/core/BarCrawlDaily.h"
#include "lab/barcrawl/core/BarCrawlGhost.h"
#include "lab/barcrawl/core/BarCrawlInput.h"
#include "lab/core/MotionMath.h"
#include "lab/core/TouchGesture.h"

// The Bar Crawl lab::Mode. BarCrawlMode.cpp is the control side (lifecycle,
// input, the run, sound); BarCrawlScreens.cpp says what each screen shows.
namespace lab::barcrawl {

enum class Screen : uint8_t { NoImu, Title, Options, Run, Paused, Result };

class BarCrawlMode final : public Mode {
 public:
  const char *id() const override { return "barcrawl"; }
  const char *label() const override { return "Bar Crawl"; }
  bool keepAwake() const override;
  void enter(Host &host, uint32_t nowMs) override;
  void exit(Host &host) override;
  void update(Host &host, uint32_t nowMs) override;
  void render(Host &host, bool full) override;
  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override;
  bool onButton(Host &host, const Input::Event &event, uint32_t nowMs) override;

 private:
  // Control (BarCrawlMode.cpp).
  void setScreen(Screen screen, uint32_t nowMs);
  void showScreen(Host &host, Screen screen, uint32_t nowMs);
  void showNote(const char *note, bool problem, uint32_t ms, uint32_t nowMs);
  void pollMotion(Host &host, uint32_t nowMs);
  bool motionStale(uint32_t nowMs) const;
  uint32_t par(ParCache &cache, uint32_t seed, Twist twist);
  void refreshDay();
  void updateWaiting(Host &host, uint32_t nowMs);
  void onOptionsTouch(Host &host, const Input::Event &event, const core::TouchGesture &released,
                      uint32_t nowMs);
  void startRun(Host &host, uint32_t nowMs);
  void restartClock();
  void updateRun(Host &host, uint32_t nowMs);
  void onEvents(const Events &events, uint32_t nowMs);
  void pauseRun(Host &host, const char *reason, uint32_t nowMs);
  void resumeRun(Host &host, uint32_t nowMs);
  void finishRun(Host &host, uint32_t nowMs);

  // What the screens show (BarCrawlScreens.cpp).
  bool titleDone() const;
  TitleInfo titleInfo() const;
  RulerInfo rulerInfo(uint32_t nowMs) const;
  FooterInfo footerInfo(uint32_t nowMs) const;
  HudInfo hudInfo(uint32_t nowMs) const;
  void drawRunFrame(DisplayManager &display, uint32_t nowMs, bool full);

  Screen screen_ = Screen::Title;
  bool imuOk_ = false;
  bool soundOk_ = false;
  bool flip_ = false;
  Sensitivity sensitivity_ = Sensitivity::Med;
  DailyState daily_;
  uint16_t runs_ = 0;  // completed runs (bc_runs): the free first run, the run hints

  // Input.
  core::LowPass tiltFilter_;
  core::TouchTracker tracker_;
  core::TapGuard tapGuard_;
  StartGate gate_;
  IdleWatch idle_;
  ListMenu menu_;
  float tiltG_ = 0.0f;
  bool haveSample_ = false;
  uint32_t lastSampleMs_ = 0;
  bool pokePending_ = false;

  // The run.
  Game game_;
  Lane lane_;
  LanePalette palette_;
  GhostTrack ghostNow_;
  SessionGhost sessionGhost_;
  const GhostTrack *ghost_ = nullptr;  // raced this run, or nullptr
  RunPlan plan_;
  int32_t runDay_ = kNoDay;            // captured at start: a run across midnight scores that day
  uint32_t runPar_ = 0;
  bool died_[kMaxCorridors] = {};
  char marks_[kMaxCorridors + 1] = {};  // "##X##"
  ResultInfo result_;

  // The day on the title.
  int32_t titleDay_ = kNoDay;
  uint32_t dayPar_ = 0;
  ParCache dayParCache_;       // today's corridors
  ParCache practiceParCache_;  // the last random practice seed

  // Notes, flashes and redraw bookkeeping; every flash is an "until" time.
  const char *pauseReason_ = nullptr;
  const char *note_ = nullptr;
  bool noteProblem_ = false;
  uint32_t noteUntilMs_ = 0;
  uint32_t penaltyUntilMs_ = 0;
  uint32_t lastNowMs_ = 0;
  uint32_t lastInputMs_ = 0;
  uint32_t lastUpdateMs_ = 0;
  uint32_t lastFrameMs_ = 0;
  HudInfo lastHud_;
  FooterInfo lastFooter_;
};

}  // namespace lab::barcrawl
