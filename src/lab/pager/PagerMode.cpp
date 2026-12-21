// Lab > Pager. The bar sits on the desk and other programs talk to it over
// Wi-Fi: messages (POST /say), progress lanes (/meter) and yes/no questions
// (/ask). See docs/lab/pager.md for the API, the tuning constants and the
// first-flash checklist; tools/barpush.sh is the command-line client.
//
// This file only wires things together. What the Pager does is decided by
// lab::pager::Presenter (core/, host-tested); here sensors become events, cues
// become notes and the current view becomes a screen. update() has no delays of
// its own; the one thing in it that can stall is the web server reading a slow
// request (see "Known limits" in the doc).
#include <WebServer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "board/BoardDisplay.h"
#include "display/DisplayManager.h"
#include "lab/LabListMenu.h"
#include "lab/LabModes.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/pager/PagerApi.h"
#include "lab/pager/PagerCues.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/PagerNet.h"
#include "lab/pager/PagerScreens.h"
#include "lab/pager/PagerSession.h"
#include "lab/pager/PagerViews.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/SampleWatchdog.h"
#include "lab/pager/core/WordPacer.h"

namespace lab {

namespace {

using namespace lab::pager;

constexpr const char *kModeId = "pager";
constexpr const char *kPrefZSign = "pg_zsign";  // char: sign of az with the screen up, 0 = unknown
constexpr size_t kMenuFixedRows = 4;            // BACK, CLEAR ALL, AUTO-START, DO NOT DISTURB
constexpr size_t kMenuRowWords = 6;

WebServer gServer(kHttpPort);
PagerSession gSession;
PagerNet gNet;
bool gRoutesRegistered = false;

enum class Stage : uint8_t {
  Leaving,    // a notice explaining why, then requestExit()
  Calibrate,  // "LAY ME FLAT, SCREEN UP, AND TAP"
  Live,
  History,    // the list menu
};

enum class Light : uint8_t { Normal, Dim, Dark };

class PagerMode final : public Mode {
 public:
  const char *id() const override { return kModeId; }
  const char *label() const override { return "Pager"; }
  bool keepAwake() const override { return true; }  // it is a desk display

  // One millis() read per entry point (enter, update, render, onTouch,
  // onButton, leave); the framework's nowMs is older than the handlers' stamps
  // and is ignored. Handlers use gSession.nowMs.
  void enter(Host &host, uint32_t) override {
    entered_ = true;
    exitRequested_ = false;
    stage_ = Stage::Live;
    light_ = Light::Normal;
    syncPending_ = false;
    tracker_.cancel();
    gSession.queue.clear();
    gSession.meters.clear();
    gSession.ask.reset();
    gSession.accessKey[0] = '\0';
    gSession.haveSample = false;
    gSession.clockWrittenToRtc = false;

    String ssid;
    String password;
    if (!host.wifiCredentials(ssid, password)) {
      leave(host, "SET WI-FI IN SETTINGS FIRST", "");
      return;
    }
    if (host.batteryPresent() && host.batteryPercent() < kLowBatteryExitPercent) {
      leave(host, "LOW BATTERY", "CHARGE ME BEFORE OPENING THE PAGER");
      return;
    }
    if (host.otaCheckBusy()) {
      leave(host, "OTA CHECK RUNNING", "TRY AGAIN SOON");
      return;
    }
    log::begin(host.storageReady());
    if (log::loadAccessKey(gSession.accessKey, sizeof(gSession.accessKey)) == log::KeyResult::BadFile) {
      // Someone wanted a key: never fall back to running without one.
      // (No '=' in the text: the tiny font has no such glyph.)
      leave(host, "PAGER.CONF KEY UNUSABLE", "/CONFIG/PAGER.CONF: THE KEY MUST BE LETTERS AND DIGITS");
      return;
    }

    screens::notice(host.display(), "CONNECTING", ssid.c_str());
    if (!gNet.connect(ssid, password, nullptr)) {
      if (!autoStartOn(host)) {
        leave(host, "WI-FI FAILED", ssid.c_str());
        return;
      }
      // AUTO-START is on, so this is a desk display, and it may simply have
      // booted faster than the router (a power cut restarts both). Stay open,
      // showing OFFLINE: PagerNet keeps asking every kReconnectAfterMs and
      // starts the server when the network appears.
      Serial.println("[pager] no Wi-Fi yet; AUTO-START is on, so staying open and retrying");
    }
    if (!gRoutesRegistered) {
      api::registerRoutes(gServer, gSession, gNet);
      gRoutesRegistered = true;
    }
    // mDNS and the server start in the first update(), where reconnects restart them too.

    lab::clock::startNetworkSync();
    syncPending_ = true;

    MotionSensor &sensor = MotionSensor::instance();
    imuPresent_ = sensor.begin();
    gSession.imuOk = imuPresent_;
    gSession.flip.reset();
    gSession.flip.configure(host.prefs().getChar(kPrefZSign, 0));
    gSession.raise.reset();
    xFlip_ = host.prefs().getBool(kPrefAxisFlip, false);
    gSession.speakerOk = lab::sound::begin();
    log::loadTail(gSession.queue);

    gSession.tinySetOk = true;
    for (int c = 32; c <= 126; ++c) {
      uint8_t rows[7];
      if (inTinySet(static_cast<char>(c)) != DisplayManager::tinyGlyphRows(static_cast<char>(c), rows)) {
        gSession.tinySetOk = false;
        Serial.printf("[pager] tiny font table mismatch at '%c'\n", static_cast<char>(c));
      }
    }

    // The one clock read of enter(), after connecting blocked for a while.
    const uint32_t startMs = millis();
    gSession.nowMs = startMs;
    gSession.presenter.reset(startMs);
    lastRevision_ = 0;
    lastView_ = View::Idle;
    tapGuard_.screenChanged(startMs);
    lastRenderMs_ = startMs;
    lastOnline_ = false;
    forceRender_ = true;
    imuWatchdog_.reset(imuPresent_, startMs);
    if (gSession.imuOk && !gSession.flip.calibrated()) {
      stage_ = Stage::Calibrate;
      stageStartMs_ = startMs;
    }
    Serial.printf("[pager] entered imu=%d zsign=%d speaker=%d log=%s key=%s\n", gSession.imuOk,
                  static_cast<int>(gSession.flip.zSign()), gSession.speakerOk, log::statusText(),
                  gSession.accessKey[0] != '\0' ? "required" : "none");
  }

  void exit(Host &host) override {
    if (!entered_) {
      return;
    }
    entered_ = false;
    stopServices();
    // setBrightnessPercent also switches the backlight back on.
    Board::Display::setBacklight(true);
    host.display().setBrightnessPercent(host.userBrightnessPercent());
    light_ = Light::Normal;
  }

  void update(Host &host, uint32_t) override {
    if (!entered_) {
      return;
    }
    const uint32_t nowMs = millis();
    gSession.nowMs = nowMs;
    if (stage_ == Stage::Leaving) {
      if (!exitRequested_ && elapsedMs(nowMs, stageStartMs_) >= kExitNoticeMs) {
        exitRequested_ = true;
        host.requestExit();
      }
      return;
    }
    if (host.batteryPresent() && host.batteryPercent() < kLowBatteryExitPercent) {
      leave(host, "LOW BATTERY", "PAGER CLOSED TO SAVE POWER");
      return;
    }

    Presenter &presenter = gSession.presenter;
    gNet.update(gServer, nowMs);  // runs the HTTP handlers, which stamp with gSession.nowMs
    lab::sound::tick(nowMs);
    pollMotion(host, nowMs);
    presenter.tick(nowMs, lab::clock::epochUtc(), host.readerWpm());

    Cue cue = Cue::None;
    while (presenter.takeCue(cue)) {
      playCue(cue);
    }
    // One line per loop: an SD append can take tens of milliseconds.
    if (Message *unlogged = gSession.queue.nextUnlogged()) {
      log::append(*unlogged);     // a failure is shown on the idle screen and in /status
      unlogged->logged = true;    // and is not retried every loop
    }
    if (syncPending_ && lab::clock::networkSyncDone()) {
      syncPending_ = false;
      lab::clock::stopNetworkSync();
      gSession.clockWrittenToRtc = lab::clock::setFromSystemTime();
    }

    const View view = presenter.view();
    if (view != lastView_) {
      lastView_ = view;
      screenChanged(nowMs);
    }
    if (gNet.online() != lastOnline_) {
      lastOnline_ = gNet.online();
      forceRender_ = true;  // the address / "OFFLINE" must not wait for the next tick
    }
    if (presenter.takeHistoryRequest() && stage_ == Stage::Live) {
      openHistory(host, nowMs);
    }
    if (stage_ == Stage::History &&
        (view == View::Ask || view == View::Dark || presenter.cardUrgent() ||
         elapsedMs(nowMs, stageStartMs_) >= kHistoryIdleCloseMs)) {
      closeStage(nowMs);
    }
    if (stage_ == Stage::Calibrate &&
        (view != View::Idle || gSession.flip.calibrated() ||
         elapsedMs(nowMs, stageStartMs_) >= kCalibratePromptMs)) {
      closeStage(nowMs);
    }

    applyLight(host, nowMs);
    drawIfNeeded(host, nowMs);
  }

  void render(Host &host, bool) override {
    if (!entered_) {
      return;
    }
    draw(host, millis());
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t) override {
    if (!entered_ || stage_ == Stage::Leaving) {
      return;
    }
    const uint32_t nowMs = millis();
    Presenter &presenter = gSession.presenter;
    if (presenter.faceDown()) {
      tracker_.cancel();  // a panel lying on the desk can ghost-touch
      return;
    }
    if (stage_ == Stage::History) {
      onHistoryTouch(host, event, nowMs);
      return;
    }
    if (event.gesture == Input::Gesture::TouchStart) {
      presenter.noteActivity(nowMs);
      // The tap you aimed at one screen must not act on the next one: a
      // finger that lands inside the guard is not tracked at all.
      if (tapGuard_.accepts(nowMs)) {
        tracker_.start(event.x, event.y, nowMs);
      }
      return;
    }
    if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
      return;
    }
    if (!Input::isTouchReleaseGesture(event.gesture) || !tracker_.active()) {
      return;
    }
    const core::TouchGesture gesture = tracker_.release(event.x, event.y, nowMs);
    if (stage_ == Stage::Calibrate) {
      if (core::isDeliberateTap(gesture)) {
        calibrateZ(host, nowMs);
      }
      return;
    }
    const View view = presenter.view();
    if (gesture.isTap) {
      presenter.onTap(event.x, nowMs);
    } else if (gesture.isVSwipe && view != View::Ask && view != View::Replay) {
      openHistory(host, nowMs);
    } else {
      presenter.noteActivity(nowMs);
    }
  }

 private:
  void draw(Host &host, uint32_t nowMs) {
    DisplayManager &display = host.display();
    switch (stage_) {
      case Stage::Leaving:
        screens::notice(display, leaveLine1_.c_str(), leaveLine2_.c_str());
        return;
      case Stage::History:
        menu_.render(display);
        return;
      case Stage::Calibrate:
        screens::calibrate(display, gSession.haveSample &&
                                        FlipDetector::signFromFlat(gSession.lastSample.az) != 0);
        return;
      case Stage::Live:
      default:
        views::draw(display, gSession, gNet, nowMs);
        return;
    }
  }

  // Everything the mode started except the screen. Idempotent.
  void stopServices() {
    if (syncPending_) {
      lab::clock::stopNetworkSync();
      syncPending_ = false;
    }
    gNet.stop(gServer);  // only touches the radio if this mode turned it on
    lab::sound::end();
  }

  // Shows why the Pager is closing and closes it kExitNoticeMs later, without blocking.
  void leave(Host &host, const char *line1, const char *line2) {
    Serial.printf("[pager] leaving: %s %s\n", line1, line2);
    stopServices();
    stage_ = Stage::Leaving;
    stageStartMs_ = millis();
    exitRequested_ = false;
    leaveLine1_ = line1;
    leaveLine2_ = line2;
    if (light_ != Light::Normal) {
      host.display().setBrightnessPercent(host.userBrightnessPercent());
      light_ = Light::Normal;
    }
    screens::notice(host.display(), line1, line2);
  }

  void closeStage(uint32_t nowMs) {
    stage_ = Stage::Live;
    screenChanged(nowMs);
    forceRender_ = true;
  }

  // Every screen change: a finger already down was aimed at the old screen.
  void screenChanged(uint32_t nowMs) {
    tapGuard_.screenChanged(nowMs);
    tracker_.cancel();
  }

  void pollMotion(Host &host, uint32_t nowMs) {
    if (!imuPresent_) {
      return;  // no sensor at entry: the idle screen says so
    }
    Presenter &presenter = gSession.presenter;
    MotionSample sample;
    const bool gotSample = MotionSensor::instance().poll(nowMs, sample);
    switch (imuWatchdog_.step(gotSample, nowMs)) {
      case SampleWatchdog::Event::Lost:
        // A sensor that cannot report "face-up" must not keep the bar dark and
        // deaf to touch: face-down ends here, and the idle screen says why
        // pick-up, tilt and face-down have stopped working.
        Serial.printf("[pager] motion sensor silent for %lu ms; face-down and pick-up are off\n",
                      static_cast<unsigned long>(kImuLostMs));
        gSession.imuOk = false;
        gSession.haveSample = false;
        gSession.flip.reset();  // keeps the learned Z sign
        gSession.raise.reset();
        presenter.setFaceDown(false, nowMs);
        forceRender_ = true;
        break;
      case SampleWatchdog::Event::Back:
        Serial.println("[pager] motion sensor is answering again");
        gSession.imuOk = true;
        forceRender_ = true;
        break;
      case SampleWatchdog::Event::None:
      default:
        break;
    }
    if (!gotSample) {
      return;
    }
    gSession.lastSample = sample;
    gSession.haveSample = true;
    switch (gSession.flip.feed(sample.az, sample.tMs)) {
      case FlipDetector::Event::FaceDown:
        presenter.setFaceDown(true, nowMs);
        break;
      case FlipDetector::Event::FaceUp:
        presenter.setFaceDown(false, nowMs);
        break;
      case FlipDetector::Event::None:
      default:
        break;
    }
    if (gSession.raise.feed(sample.ax, sample.ay, sample.az, sample.tMs)) {
      presenter.onRaise(nowMs);
    }
    gSession.lastLongAxisG = longAxisG(sample, host.orientation(), xFlip_);
    presenter.onTilt(gSession.lastLongAxisG, nowMs);
  }

  void calibrateZ(Host &host, uint32_t nowMs) {
    const int8_t sign = gSession.haveSample ? FlipDetector::signFromFlat(gSession.lastSample.az) : 0;
    if (sign == 0) {
      forceRender_ = true;  // the screen says "NOT FLAT YET"
      return;
    }
    if (host.prefs().putChar(kPrefZSign, sign) == 0) {
      Serial.println("[pager] could not save pg_zsign; face-down DND works until the Pager closes");
    }
    gSession.flip.configure(sign);
    Serial.printf("[pager] z sign learned: %d\n", static_cast<int>(sign));
    closeStage(nowMs);
  }

  // One brightness call per transition, never per frame.
  void applyLight(Host &host, uint32_t nowMs) {
    const Presenter &presenter = gSession.presenter;
    const Light want = presenter.faceDown() ? Light::Dark
                       : (stage_ == Stage::Live && presenter.dimmed(nowMs) ? Light::Dim : Light::Normal);
    if (want == light_) {
      return;
    }
    DisplayManager &display = host.display();
    if (want == Light::Dark) {
      screens::dark(display);
      Board::Display::setBacklight(false);
    } else {
      const uint8_t user = host.userBrightnessPercent();
      // Also switches the backlight back on after face-down.
      display.setBrightnessPercent(want == Light::Dim ? std::min(kIdleDimPercent, user) : user);
      forceRender_ = true;
    }
    light_ = want;
  }

  bool anyLanePulsing() const {
    for (size_t i = 0; i < kMaxMeters; ++i) {
      const Lane *lane = gSession.meters.displayLane(i);
      if (lane != nullptr && lane->state == LaneState::Waiting) {
        return true;
      }
    }
    return false;
  }

  // Changes whenever the view must be redrawn although nothing happened:
  // heartbeat dot, ages and countdowns once a second, pulses faster.
  uint32_t animationPhase(View view, uint32_t nowMs) const {
    const Presenter &presenter = gSession.presenter;
    switch (view) {
      case View::Replay:
        return static_cast<uint32_t>(presenter.replayIndex(nowMs));
      case View::Card:
        return presenter.cardUrgent() ? nowMs / kUrgentPulseMs : nowMs / kSlowRedrawMs;
      case View::Meters:
        return anyLanePulsing() ? nowMs / kMeterPulseMs : nowMs / kSlowRedrawMs;
      case View::Ask:
        return presenter.askFlashSide() >= 0 ? nowMs / views::kAskFlashBlinkMs : nowMs / kSlowRedrawMs;
      case View::Dark:
        return 0;
      default:
        return nowMs / kSlowRedrawMs;
    }
  }

  void drawIfNeeded(Host &host, uint32_t nowMs) {
    const Presenter &presenter = gSession.presenter;
    const View view = presenter.view();
    if (view == View::Dark || stage_ == Stage::History) {
      lastRevision_ = presenter.revision();  // nothing to draw: the backlight is off / the list is up
      return;
    }
    const uint32_t phase = stage_ == Stage::Calibrate ? nowMs / kSlowRedrawMs : animationPhase(view, nowMs);
    const bool wordChanged = view == View::Replay && phase != lastPhase_;
    if (!forceRender_ && presenter.revision() == lastRevision_ && phase == lastPhase_) {
      return;
    }
    // A flood of requests must not turn into a flood of 35 ms flushes.
    const uint32_t gap = view == View::Meters ? kMeterRedrawMs : kMinRenderGapMs;
    if (!forceRender_ && !wordChanged && elapsedMs(nowMs, lastRenderMs_) < gap) {
      return;
    }
    forceRender_ = false;
    lastRevision_ = presenter.revision();
    lastPhase_ = phase;
    lastRenderMs_ = nowMs;
    draw(host, nowMs);
  }

  // --- History / menu --------------------------------------------------------

  static bool autoStartOn(Host &host) {
    return host.prefs().getString(kPrefBootMode, "") == kModeId;
  }
  static String autoStartRow(Host &host) {
    return String("AUTO-START: ") + (autoStartOn(host) ? "ON" : "OFF");
  }
  static String dndRow() {
    return String("DO NOT DISTURB: ") + (gSession.presenter.manualDnd() ? "ON" : "OFF");
  }

  void openHistory(Host &host, uint32_t nowMs) {
    std::vector<String> items;
    items.reserve(kMenuFixedRows + kHistorySize);
    items.push_back("BACK");
    items.push_back("CLEAR ALL");
    items.push_back(autoStartRow(host));
    items.push_back(dndRow());
    historyCount_ = 0;
    for (size_t i = 0; i < kHistorySize; ++i) {
      const Message *message = gSession.queue.newest(i);
      if (message == nullptr) {
        break;
      }
      char words[kMenuRowWords * (kMaxTokenChars + 1)];
      char age[20];
      firstWords(message->text, kMenuRowWords, words, sizeof(words));
      views::formatAge(*message, nowMs, age, sizeof(age));
      String row(message->priority == Priority::Urgent ? "! " : "");
      row += words;
      if (age[0] != '\0') {
        row += " - ";
        row += age;
      }
      items.push_back(row);
      historyIds_[historyCount_++] = message->id;
    }
    gSession.presenter.historyOpened();
    menu_.setItems(std::move(items), 0);
    stage_ = Stage::History;
    stageStartMs_ = nowMs;
    screenChanged(nowMs);
    menu_.render(host.display());
  }

  void onHistoryTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
    stageStartMs_ = nowMs;  // any touch keeps the list open
    // ...and counts as use, or the idle screen would come back already dimmed.
    gSession.presenter.noteActivity(nowMs);
    const ListMenu::Action action = menu_.onTouch(event, nowMs);
    if (action == ListMenu::Action::Moved) {
      menu_.render(host.display());
      return;
    }
    if (action != ListMenu::Action::Selected) {
      return;
    }
    Presenter &presenter = gSession.presenter;
    const size_t row = menu_.selected();
    switch (row) {
      case 0:
        closeStage(nowMs);
        return;
      case 1:
        presenter.clearAll();
        if (!log::clear()) {
          Serial.println("[pager] CLEAR ALL: the log files could not be deleted");
        }
        closeStage(nowMs);
        return;
      case 2:
        host.setAutoOpenOnBoot(autoStartOn(host) ? nullptr : kModeId);
        menu_.setItem(2, autoStartRow(host));  // re-read: shows what was really saved
        menu_.render(host.display());
        return;
      case 3:
        presenter.setManualDnd(!presenter.manualDnd(), nowMs);
        menu_.setItem(3, dndRow());
        menu_.render(host.display());
        return;
      default:
        if (row - kMenuFixedRows < historyCount_) {
          presenter.replayFromHistory(historyIds_[row - kMenuFixedRows], nowMs);
        }
        closeStage(nowMs);
        return;
    }
  }

  bool entered_ = false;
  bool exitRequested_ = false;
  Stage stage_ = Stage::Live;
  uint32_t stageStartMs_ = 0;
  String leaveLine1_;
  String leaveLine2_;
  Light light_ = Light::Normal;
  bool syncPending_ = false;
  bool xFlip_ = false;
  bool imuPresent_ = false;  // the sensor answered at entry
  SampleWatchdog imuWatchdog_;

  core::TouchTracker tracker_;
  core::TapGuard tapGuard_;
  View lastView_ = View::Idle;

  bool forceRender_ = false;
  bool lastOnline_ = false;
  uint32_t lastRevision_ = 0;
  uint32_t lastPhase_ = 0;
  uint32_t lastRenderMs_ = 0;

  ListMenu menu_;
  uint16_t historyIds_[kHistorySize] = {};
  size_t historyCount_ = 0;
};

}  // namespace

Mode &pagerMode() {
  static PagerMode mode;
  return mode;
}

}  // namespace lab
