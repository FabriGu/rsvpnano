// Lab > Bar Crawl: a tilt-driven one-line dungeon with a daily corridor.
//
// The whole 640 px bar is the dungeon and the joystick. Rules, generator and
// lane drawing are Arduino-free in core/ (host-tested in
// test/test_lab_barcrawl); this file is the glue: sensor -> Inputs, screens,
// preferences, sound. Tuning lives in core/BarCrawlTuning.h and the on-device
// tuning pass in docs/lab/bar-crawl.md.
//
// Controls: tilt runs, a tap pokes, an up-down flick fires the charged quake.
// The panel is single-touch and a tap is only seen once the glass is empty,
// so a finger resting on it blocks every tap: each screen says so while one
// does (touchRests). During a run BOOT pauses and PWR is swallowed so a grip
// cannot quit; everywhere else the buttons keep their Lab meaning. A run
// nobody is playing pauses itself (IdleWatch) so the device can go to standby.
#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/LabModes.h"
#include "lab/barcrawl/BarCrawlView.h"
#include "lab/barcrawl/core/BarCrawlDaily.h"
#include "lab/barcrawl/core/BarCrawlGame.h"
#include "lab/barcrawl/core/BarCrawlGhost.h"
#include "lab/barcrawl/core/BarCrawlInput.h"
#include "lab/barcrawl/core/BarCrawlLane.h"
#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/core/MotionMath.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"

namespace lab {

namespace {

using namespace barcrawl;

// Preference keys (NVS namespace "rsvp", prefix bc_).
constexpr const char *kPrefSens = "bc_sens";        // uchar 0..2: Low / Med / High
constexpr const char *kPrefDay = "bc_day";          // int: local day number of the scored run
constexpr const char *kPrefDayMs = "bc_day_ms";     // uint: its time
constexpr const char *kPrefStreak = "bc_streak";    // ushort
constexpr const char *kPrefBestMs = "bc_best_ms";   // uint: best scored run ever

constexpr uint16_t kTitleFlickMs = 900;  // how long the title shows a recognised flick

constexpr const char *kReasonStall = "PAUSED ITSELF AFTER A STALL";
constexpr const char *kReasonSensor = "MOTION SENSOR STOPPED ANSWERING";
constexpr const char *kReasonStill = "PAUSED ITSELF - THE BAR IS NOT MOVING";
constexpr const char *kReasonNoProgress = "PAUSED ITSELF - NO PROGRESS FOR A WHILE";
// Shown while a finger rests on the glass (see touchRests): the footer hint
// has 27 characters, the full-width lines 43.
constexpr const char *kHintLiftThumb = "LIFT THUMB - TAP TO POKE";
constexpr const char *kNoteLiftThumb = "LIFT YOUR THUMB OFF THE GLASS, THEN TAP";

enum class Screen : uint8_t { NoImu, Title, Run, Paused, Result };

class BarCrawlMode final : public Mode {
 public:
  const char *id() const override { return "barcrawl"; }
  const char *label() const override { return "Bar Crawl"; }

  // Awake for the whole run (nobody touches the screen while tilting), and
  // for 30 s after the last touch or button elsewhere. A run cannot hold the
  // device awake for ever: updateRun pauses one that nobody is playing.
  bool keepAwake() const override {
    return screen_ == Screen::Run ||
           static_cast<int32_t>(lastNowMs_ - lastInputMs_) < static_cast<int32_t>(kKeepAwakeAfterInputMs);
  }

  void enter(Host &host, uint32_t nowMs) override {
    imuOk_ = MotionSensor::instance().begin();
    Preferences &prefs = host.prefs();
    flip_ = prefs.getBool(kPrefAxisFlip, false);
    sensitivity_ = sensitivityFromIndex(prefs.getUChar(kPrefSens, kDefaultSensitivity));
    daily_.day = prefs.getInt(kPrefDay, kNoDay);
    daily_.dayMs = prefs.getUInt(kPrefDayMs, 0);
    daily_.streak = prefs.getUShort(kPrefStreak, 0);
    daily_.bestMs = prefs.getUInt(kPrefBestMs, 0);

    soundOk_ = sound::begin();
    if (!soundOk_) {
      Serial.println("[lab-barcrawl] speaker unavailable: visual cues only");
    }
    if (!imuOk_) {
      Serial.println("[lab-barcrawl] no motion sensor: mode cannot run");
    }

    detector_.configure(kQuakeShake);
    tiltFilter_.reset();
    tiltG_ = 0.0f;
    haveSample_ = false;
    lastSampleMs_ = millis();  // begin() above may have blocked
    pokePending_ = false;
    quakePending_ = false;
    titleNote_ = nullptr;
    titleFlick_ = false;
    tracker_.cancel();
    touchHeld_ = false;
    game_.stop();
    screen_ = imuOk_ ? Screen::Title : Screen::NoImu;
    lastNowMs_ = nowMs;
    lastInputMs_ = nowMs;
    lastTitleDrawMs_ = nowMs;
  }

  // Idempotent. An unfinished run is simply dropped: nothing is scored.
  void exit(Host &) override {
    sound::end();
    game_.stop();
    tracker_.cancel();
    touchHeld_ = false;
    if (screen_ != Screen::NoImu) {
      screen_ = Screen::Title;
    }
  }

  void update(Host &host, uint32_t nowMs) override {
    lastNowMs_ = nowMs;
    sound::tick(nowMs);
    pollMotion(host, nowMs);
    updateTouchHeld(host, nowMs);
    switch (screen_) {
      case Screen::Title:
        updateTitle(host, nowMs);
        break;
      case Screen::Run:
        updateRun(host, nowMs);
        break;
      case Screen::NoImu:
      case Screen::Paused:
      case Screen::Result:
        quakePending_ = false;
        break;
    }
  }

  void render(Host &host, bool full) override {
    DisplayManager &display = host.display();
    switch (screen_) {
      case Screen::NoImu:
        if (full) {
          drawNoMotionSensor(display);
        }
        break;
      case Screen::Title:
        if (full) {
          drawTitle(display, titleInfo(), rulerInfo(lastNowMs_));
        } else {
          drawTitleRuler(display, rulerInfo(lastNowMs_), true);
        }
        break;
      case Screen::Run:
        drawRunFrame(display, lastNowMs_, full);
        break;
      case Screen::Paused:
        if (full) {
          drawPaused(display, hudInfo(lastNowMs_), pauseReason_,
                     touchHeld_ ? kNoteLiftThumb : nullptr);
        }
        break;
      case Screen::Result:
        if (full) {
          result_.note = touchHeld_ ? kNoteLiftThumb : nullptr;
          drawResult(display, result_);
        }
        break;
    }
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    lastInputMs_ = nowMs;
    lastTouchEventMs_ = nowMs;
    const Input::Gesture gesture = event.gesture;
    // One finger is followed from landing to lift on every screen: its hold
    // time is what tells a tap from a resting thumb.
    if (gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
      idle_.noteInput(nowMs);
      return;
    }
    if (gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
      return;
    }
    if (!Input::isTouchReleaseGesture(gesture)) {
      return;
    }
    const core::TouchGesture released = tracker_.release(event.x, event.y, nowMs);
    idle_.noteInput(nowMs);
    const bool tapped = gesture == Input::Gesture::Tapped;
    switch (screen_) {
      case Screen::NoImu:
        if (tapped) {
          host.requestExit();
        }
        break;
      case Screen::Title:
        onTitleRelease(host, gesture, released, nowMs);
        break;
      case Screen::Run:
        // On release only: never TouchStart (a thumb settling), never a swipe.
        if (isPokeRelease(tapped, released)) {
          pokePending_ = true;
        }
        break;
      case Screen::Paused:
        if (tapped) {
          resumeRun(host, nowMs);
        }
        break;
      case Screen::Result:
        // The last poke of a run must not start the next one.
        if (tapped && nowMs - resultShownMs_ >= kResultTapGuardMs) {
          startRun(host, nowMs);
        }
        break;
    }
  }

  // Consumes buttons only while a live run would otherwise be lost: BOOT
  // pauses, PWR does nothing. Holds, and every button on the other screens,
  // keep the Lab's standard meaning (BOOT: Lab list, PWR: main menu, BOOT
  // hold: standby).
  bool onButton(Host &host, const Input::Event &event, uint32_t nowMs) override {
    lastInputMs_ = nowMs;
    idle_.noteInput(nowMs);
    if (screen_ != Screen::Run || event.gesture != Input::Gesture::ShortPressed) {
      return false;
    }
    if (Input::hasControl(event.controls, Input::InputPrimary)) {
      pauseRun(host, nullptr);
      return true;
    }
    return Input::hasControl(event.controls, Input::InputPower);
  }

 private:
  // --- Sensor -------------------------------------------------------------------

  void pollMotion(Host &host, uint32_t nowMs) {
    if (!imuOk_) {
      return;
    }
    MotionSample sample;
    if (!MotionSensor::instance().poll(nowMs, sample)) {
      return;
    }
    const float dtMs = haveSample_ ? static_cast<float>(sample.tMs - lastSampleMs_) : 0.0f;
    lastSampleMs_ = sample.tMs;
    haveSample_ = true;
    tiltG_ = tiltFilter_.update(longAxisG(sample, host.orientation(), flip_), dtMs, kTiltTauMs);
    if (feedQuakeDetector(detector_, sample.ax, sample.ay, sample.az, sample.tMs)) {
      quakePending_ = true;
    }
  }

  // --- Resting finger -------------------------------------------------------------

  // Keeps touchHeld_ (what the screens show) in step with the tracker. A
  // finger left on the glass makes every tap invisible, which would otherwise
  // look like a dead control.
  void updateTouchHeld(Host &host, uint32_t nowMs) {
    if (tracker_.active() &&
        static_cast<int32_t>(nowMs - lastTouchEventMs_) > static_cast<int32_t>(kTouchEventStaleMs)) {
      Serial.println("[lab-barcrawl] touch events stopped without a release: contact dropped");
      tracker_.cancel();
    }
    const bool held = touchRests(tracker_, nowMs);
    if (held == touchHeld_) {
      return;
    }
    touchHeld_ = held;
    // The run's footer picks the hint up on its next frame; the still screens
    // need a repaint.
    if (screen_ == Screen::Title || screen_ == Screen::Paused || screen_ == Screen::Result) {
      render(host, true);
    }
  }

  // No new sample for kSampleStaleMs: the sensor stopped answering (a healthy
  // one reports at least every 100 ms even lying still). enter() starts the
  // clock, so the first frames are not "stale". Sample times are millis()
  // taken after nowMs, hence the signed difference.
  bool motionStale(uint32_t nowMs) const {
    return static_cast<int32_t>(nowMs - lastSampleMs_) > static_cast<int32_t>(kSampleStaleMs);
  }

  // --- Title --------------------------------------------------------------------

  int32_t today() const { return clock::valid() ? clock::localDayNumber() : kNoDay; }

  TitleInfo titleInfo() {
    TitleInfo info;
    titleDay_ = today();
    info.clockValid = titleDay_ != kNoDay;
    if (info.clockValid) {
      info.date = clock::formatLocal(false);
    }
    info.streak = currentStreak(daily_, titleDay_);
    info.bestMs = daily_.bestMs;
    info.dailyDone = info.clockValid && !dailyAvailable(daily_, titleDay_);
    info.dayMs = daily_.dayMs;
    info.sensitivity = sensitivity_;
    info.soundOk = soundOk_;
    info.note = titleNote_ != nullptr ? titleNote_ : (touchHeld_ ? kNoteLiftThumb : nullptr);
    return info;
  }

  RulerInfo rulerInfo(uint32_t nowMs) const {
    RulerInfo info;
    info.haveTilt = !motionStale(nowMs);
    info.tiltG = tiltG_;
    info.sensitivity = sensitivity_;
    info.flick = titleFlick_;
    return info;
  }

  void updateTitle(Host &host, uint32_t nowMs) {
    if (quakePending_) {
      // The title doubles as the flick check for tuning kQuakeShake.
      quakePending_ = false;
      titleFlick_ = true;
      titleFlickMs_ = nowMs;
      sound::note(kQuakeNoiseHz, kQuakeNoiseMs / 2, 0.5f, core::Wave::Noise);
    } else if (titleFlick_ && nowMs - titleFlickMs_ >= kTitleFlickMs) {
      titleFlick_ = false;
    }
    if (nowMs - lastTitleDrawMs_ < kTitleRedrawMs) {
      return;
    }
    lastTitleDrawMs_ = nowMs;
    if (today() != titleDay_) {
      render(host, true);  // midnight, or the clock was just set
      return;
    }
    render(host, false);
  }

  void onTitleRelease(Host &host, Input::Gesture gesture, const core::TouchGesture &released,
                      uint32_t nowMs) {
    if (gesture == Input::Gesture::Tapped) {
      startRun(host, nowMs);
      return;
    }
    // On a 172 px tall screen most vertical swipes start near an edge, so the
    // edge-swipe gestures count here too.
    int step = 0;
    if (gesture == Input::Gesture::TopEdgeSwiped) {
      step = -1;
    } else if (gesture == Input::Gesture::BottomEdgeSwiped) {
      step = 1;
    } else if (released.isVSwipe) {
      step = released.dy < 0 ? 1 : -1;  // up = more sensitive
    }
    if (step == 0) {
      return;
    }
    const int next = (static_cast<int>(sensitivity_) + step + 3) % 3;
    sensitivity_ = static_cast<Sensitivity>(next);
    titleNote_ = nullptr;
    if (host.prefs().putUChar(kPrefSens, static_cast<uint8_t>(next)) == 0) {
      Serial.println("[lab-barcrawl] could not save bc_sens");
      titleNote_ = "COULD NOT SAVE SENSITIVITY (STORAGE ERROR)";
    }
    render(host, true);
  }

  // --- Run ----------------------------------------------------------------------

  void startRun(Host &host, uint32_t nowMs) {
    if (motionStale(nowMs)) {
      // Refused, and said so: only the title can show why (its ruler reads NO
      // MOTION DATA), so a tap on the result screen goes back there.
      Serial.println("[lab-barcrawl] no motion samples: run not started");
      screen_ = Screen::Title;
      render(host, true);
      return;
    }
    runDay_ = today();
    const bool clockOk = runDay_ != kNoDay;
    // With a clock every run is the day's corridors: the first completed one
    // is scored, later ones are practice against this session's ghost.
    // Without one only random practice is offered.
    runScored_ = clockOk && dailyAvailable(daily_, runDay_);
    runOnDailySeed_ = clockOk;
    runSeed_ = clockOk ? dailySeed(runDay_) : practiceSeed(micros());
    ghostRace_ = runOnDailySeed_ && ghostBestValid_ && ghostBestSeed_ == runSeed_;
    ghostNow_.clear();

    game_.startRun(runSeed_, sensitivity_);
    detector_.reset();
    pokePending_ = false;
    quakePending_ = false;
    penaltyFlash_ = false;
    footerNote_ = nullptr;
    titleNote_ = nullptr;
    pauseReason_ = nullptr;
    lastUpdateMs_ = nowMs;
    lastFrameMs_ = nowMs;
    idle_.reset(tiltG_, nowMs);
    screen_ = Screen::Run;
    Serial.printf("[lab-barcrawl] run start seed %lu %s\n", static_cast<unsigned long>(runSeed_),
                  runScored_ ? "daily" : "practice");
    render(host, true);
  }

  void updateRun(Host &host, uint32_t nowMs) {
    const uint32_t dtMs = nowMs - lastUpdateMs_;
    lastUpdateMs_ = nowMs;
    // After a stall the samples are old too; that case is the game's own
    // auto-pause below, not a sensor fault.
    if (dtMs <= kAutoPauseGapMs && motionStale(nowMs)) {
      // Visible, not silent: the hero would otherwise keep running on the
      // last tilt reading.
      Serial.println("[lab-barcrawl] motion samples stopped: pausing");
      pauseRun(host, kReasonSensor);
      return;
    }

    Inputs inputs;
    inputs.tiltG = tiltG_;
    inputs.poke = pokePending_;
    inputs.quake = quakePending_;
    inputs.suspect = detector_.suspect(millis());
    if (inputs.quake) {
      idle_.noteInput(nowMs);  // a flick is somebody playing
    }
    pokePending_ = false;
    quakePending_ = false;

    const Events events = game_.advance(dtMs, inputs);
    onEvents(events, nowMs);
    if (events.has(Events::AutoPaused)) {
      pauseReason_ = kReasonStall;
      screen_ = Screen::Paused;
      render(host, true);
      return;
    }
    if (game_.phase() == Phase::Playing) {
      ghostNow_.record(game_.playMs(), game_.corridorIndex(), game_.hero().x);
    }
    if (events.has(Events::RunDone)) {
      finishRun(host, nowMs);
      return;
    }
    if (events.has(Events::Clear)) {
      idle_.noteProgress(nowMs);
    }
    // A run nobody is playing never ends by itself and keeps the device awake
    // (keepAwake). Paused, the 30 s window runs out and standby takes over.
    const IdleVerdict verdict = idle_.update(tiltG_, nowMs);
    if (verdict != IdleVerdict::Playing) {
      Serial.println("[lab-barcrawl] nobody is playing: pausing");
      pauseRun(host, verdict == IdleVerdict::Still ? kReasonStill : kReasonNoProgress);
      return;
    }
    if (nowMs - lastFrameMs_ >= kFrameMs) {
      lastFrameMs_ = nowMs;
      drawRunFrame(host.display(), nowMs, false);
    }
  }

  // Sound cues; every one has a visual twin in the lane, HUD or footer.
  void onEvents(const Events &events, uint32_t nowMs) {
    if (events.has(Events::Death)) {
      penaltyFlash_ = true;
      penaltyFlashMs_ = nowMs;
      // No sound::clear() first: the sequencer applies it on the audio task
      // and would drop this note with the rest.
      sound::note(kDeathHz, kDeathNoteMs);
      return;
    }
    if (events.has(Events::Quake)) {
      sound::note(kQuakeNoiseHz, kQuakeNoiseMs, 0.6f, core::Wave::Noise);
    } else if (events.has(Events::QuakeDenied)) {
      footerNote_ = "QUAKE NOT CHARGED";
      footerNoteMs_ = nowMs;
    }
    if (events.has(Events::Poke)) {
      sound::note(kPokeHz, kPokeNoteMs);
    }
    if (events.has(Events::Kill)) {
      sound::note(kKillHz1, kKillNoteMs);
      sound::note(kKillHz2, kKillNoteMs);
    }
    if (events.has(Events::Clear)) {
      for (uint16_t hz : kClearHz) {
        sound::note(hz, kClearNoteMs);
      }
    }
  }

  void pauseRun(Host &host, const char *reason) {
    game_.setPaused(true);
    pauseReason_ = reason;
    screen_ = Screen::Paused;
    render(host, true);
  }

  void resumeRun(Host &host, uint32_t nowMs) {
    if (motionStale(nowMs)) {
      pauseReason_ = kReasonSensor;
      render(host, true);
      return;
    }
    game_.setPaused(false);
    detector_.reset();
    pokePending_ = false;
    quakePending_ = false;
    pauseReason_ = nullptr;
    lastUpdateMs_ = nowMs;
    lastFrameMs_ = nowMs;
    idle_.reset(tiltG_, nowMs);
    screen_ = Screen::Run;
    render(host, true);
  }

  bool saveDaily(Host &host) {
    Preferences &prefs = host.prefs();
    bool ok = prefs.putInt(kPrefDay, daily_.day) != 0;
    ok = prefs.putUInt(kPrefDayMs, daily_.dayMs) != 0 && ok;
    ok = prefs.putUShort(kPrefStreak, daily_.streak) != 0 && ok;
    ok = prefs.putUInt(kPrefBestMs, daily_.bestMs) != 0 && ok;
    if (!ok) {
      Serial.println("[lab-barcrawl] could not save the daily result");
    }
    return ok;
  }

  void finishRun(Host &host, uint32_t nowMs) {
    result_ = ResultInfo{};
    result_.runMs = game_.totalMs();
    result_.deaths = game_.deaths();
    result_.clockValid = runDay_ != kNoDay;

    if (runScored_) {
      const DailyOutcome outcome = recordDailyRun(daily_, runDay_, result_.runMs);
      result_.scored = outcome.scored;
      result_.newBest = outcome.newBest;
      if (outcome.scored) {
        result_.saveFailed = !saveDaily(host);
        result_.date = clock::formatLocal(false);
      }
    }
    result_.bestMs = daily_.bestMs;
    result_.streak = daily_.streak;

    // The ghost is the best run on these corridors since boot (RAM only).
    if (runOnDailySeed_) {
      if (!ghostBestValid_ || ghostBestSeed_ != runSeed_ || result_.runMs < ghostBestMs_) {
        ghostBest_ = ghostNow_;
        ghostBestMs_ = result_.runMs;
        ghostBestSeed_ = runSeed_;
        ghostBestValid_ = true;
      }
      result_.haveSessionBest = true;
      result_.sessionBestMs = ghostBestMs_;
    }

    Serial.printf("[lab-barcrawl] run done %lu ms, %u deaths%s\n",
                  static_cast<unsigned long>(result_.runMs), static_cast<unsigned>(result_.deaths),
                  result_.scored ? ", scored" : "");
    game_.stop();
    resultShownMs_ = nowMs;
    screen_ = Screen::Result;
    render(host, true);
  }

  // --- Run drawing --------------------------------------------------------------

  HudInfo hudInfo(uint32_t nowMs) {
    if (penaltyFlash_ && nowMs - penaltyFlashMs_ >= kPenaltyFlashMs) {
      penaltyFlash_ = false;
    }
    HudInfo info;
    info.corridor = game_.corridorIndex();
    info.corridors = game_.corridorsInRun();
    info.totalMs = game_.totalMs();
    info.penaltyFlash = penaltyFlash_;
    info.daily = runScored_;
    return info;
  }

  // Early corridors explain themselves; later the footer only reports the quake.
  FooterInfo footerInfo(uint32_t nowMs) {
    if (footerNote_ != nullptr && nowMs - footerNoteMs_ >= kFooterNoteMs) {
      footerNote_ = nullptr;
    }
    FooterInfo info;
    info.chargeMs = game_.quakeChargeMs();
    if (footerNote_ != nullptr) {
      info.hint = footerNote_;
      info.alert = true;
    } else if (touchHeld_) {
      info.hint = kHintLiftThumb;  // taps are invisible until the glass is empty
      info.alert = true;
    } else if (game_.corridorIndex() == 0) {
      info.hint = "PUSH THE BLOCK INTO THE SAW";
    } else if (game_.corridorIndex() == 1) {
      info.hint = "CROSS LAVA WHILE IT IS LOW";
    } else if (game_.quakeReady()) {
      info.hint = "FLICK UP-DOWN FOR A QUAKE";  // a flick, not an end-to-end shake
    }
    return info;
  }

  static void laneColumn(void *ctx, int x, int yStart, int count, uint16_t *pixels) {
    (void)yStart;
    static_cast<BarCrawlMode *>(ctx)->lane_.column(x, count, pixels);
  }

  void drawRunFrame(DisplayManager &display, uint32_t nowMs, bool full) {
    const HudInfo hud = hudInfo(nowMs);
    const FooterInfo footer = footerInfo(nowMs);
    const uint32_t hudKey = (hud.totalMs / 100) * 16u + hud.corridor * 2u + (hud.penaltyFlash ? 1u : 0u);
    // The meter moves 2 px per bucket; the hint pointer changes with the text.
    const uint32_t footerKey = (footer.chargeMs * 48u / kQuakeRechargeMs) ^
                               (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(footer.hint)) << 6);

    if (full) {
      palette_ = lanePalette(display);
      display.canvasClear();
      drawHud(display, hud);
      drawFooter(display, footer);
      display.canvasFlushBand(0, kLaneTop);
      display.canvasFlushBand(kLaneBottom, display.canvasHeight());
      lastHudKey_ = hudKey;
      lastFooterKey_ = footerKey;
      lastFooterMs_ = nowMs;
    }

    // Lane: built column by column from the entity array, no frame buffer.
    float ghostX = 0.0f;
    const bool ghostVisible =
        ghostRace_ && ghostBest_.lookup(game_.playMs(), game_.corridorIndex(), ghostX);
    lane_.prepare(game_, palette_, nowMs, ghostVisible, ghostX);
    display.flushColumnsDirect(kLaneTop, kLaneBottom, &BarCrawlMode::laneColumn, this);

    if (full) {
      return;
    }
    if (hudKey != lastHudKey_) {
      lastHudKey_ = hudKey;
      drawHud(display, hud);
      display.canvasFlushBand(kHudTop, kHudBottom);
    }
    if (footerKey != lastFooterKey_ && nowMs - lastFooterMs_ >= kFooterMinRedrawMs) {
      lastFooterKey_ = footerKey;
      lastFooterMs_ = nowMs;
      drawFooter(display, footer);
      display.canvasFlushBand(kFooterTop, kFooterBottom);
    }
  }

  // --- State --------------------------------------------------------------------

  Screen screen_ = Screen::Title;
  bool imuOk_ = false;
  bool soundOk_ = false;
  bool flip_ = false;
  Sensitivity sensitivity_ = Sensitivity::Med;

  core::ShakeDetector detector_{kQuakeShake};
  core::LowPass tiltFilter_;
  core::TouchTracker tracker_;
  IdleWatch idle_;
  bool touchHeld_ = false;       // a finger is resting on the glass, and the screen says so
  uint32_t lastTouchEventMs_ = 0;
  float tiltG_ = 0.0f;
  bool haveSample_ = false;
  uint32_t lastSampleMs_ = 0;
  bool pokePending_ = false;
  bool quakePending_ = false;

  Game game_;
  Lane lane_;
  LanePalette palette_;
  GhostTrack ghostNow_;
  GhostTrack ghostBest_;
  bool ghostBestValid_ = false;
  bool ghostRace_ = false;
  uint32_t ghostBestMs_ = 0;
  uint32_t ghostBestSeed_ = 0;

  DailyState daily_;
  int32_t runDay_ = kNoDay;
  int32_t titleDay_ = kNoDay;
  uint32_t runSeed_ = 0;
  bool runScored_ = false;      // this run will be today's scored one if completed
  bool runOnDailySeed_ = false;
  ResultInfo result_;

  const char *pauseReason_ = nullptr;
  const char *footerNote_ = nullptr;
  const char *titleNote_ = nullptr;
  bool titleFlick_ = false;
  bool penaltyFlash_ = false;
  uint32_t titleFlickMs_ = 0;
  uint32_t footerNoteMs_ = 0;
  uint32_t penaltyFlashMs_ = 0;
  uint32_t lastNowMs_ = 0;
  uint32_t lastInputMs_ = 0;
  uint32_t lastUpdateMs_ = 0;
  uint32_t lastFrameMs_ = 0;
  uint32_t lastFooterMs_ = 0;
  uint32_t lastTitleDrawMs_ = 0;
  uint32_t resultShownMs_ = 0;
  uint32_t lastHudKey_ = 0;
  uint32_t lastFooterKey_ = 0;
};

}  // namespace

Mode &barCrawlMode() {
  static BarCrawlMode mode;
  return mode;
}

}  // namespace lab
