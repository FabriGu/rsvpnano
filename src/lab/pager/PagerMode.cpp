// Lab > Pager. The bar sits on the desk and other programs talk to it over
// Wi-Fi: messages (POST /say), progress lanes (/meter) and yes/no questions
// (/ask). See docs/lab/pager.md for the API, the tuning constants and the
// first-flash checklist; tools/barpush.sh is the command-line client.
//
// This file only wires things together. What the Pager does is decided by
// lab::pager::Presenter (core/, host-tested); here sensors become events, cues
// become sounds and the current view becomes a screen. update() has no delays
// of its own; the one thing in it that can stall is the web server reading a
// slow request (see "Known limits" in the doc).
#include <WebServer.h>

#include <algorithm>
#include <cstdio>

#include "board/BoardDisplay.h"
#include "display/DisplayManager.h"
#include "lab/LabModes.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/pager/PagerApi.h"
#include "lab/pager/PagerHistory.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/PagerNet.h"
#include "lab/pager/PagerScreens.h"
#include "lab/pager/PagerSession.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerStrings.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/SampleWatchdog.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

namespace lab {

namespace {

using namespace lab::pager;
namespace str = lab::pager::strings;

constexpr const char *kModeId = "pager";
constexpr uint32_t kConnectRedrawMs = 1000;     // the CONNECTING dots

WebServer gServer(kHttpPort);
PagerSession gSession;
PagerNet gNet;
bool gRoutesRegistered = false;

enum class Stage : uint8_t {
  Leaving,  // a notice explaining why; a tap (or BOOT) closes, or a timer
  Live,
  History,  // the options and history list
};

enum class Light : uint8_t { Normal, Dim, Dark };

// FNV-1a over canvas rows y0..y1-1: which bands of the frame changed.
uint32_t hashRows(DisplayManager &display, int y0, int y1) {
  const uint16_t *pixels = display.canvasPixels();
  if (pixels == nullptr) {
    return 0;
  }
  uint32_t hash = 2166136261u;
  const int width = display.canvasWidth();
  for (int y = y0; y < y1; ++y) {
    const uint16_t *row = pixels + y * display.canvasStride();
    for (int x = 0; x < width; ++x) {
      hash = (hash ^ row[x]) * 16777619u;
    }
  }
  return hash;
}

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
    // Now, not only after connecting: a notice shown on the way out below
    // must not inherit the last session's face-down (it would drop every tap).
    gSession.presenter.reset(millis());
    gSession.accessKey[0] = '\0';
    gSession.haveSample = false;
    gSession.clockWrittenToRtc = false;

    String ssid;
    String password;
    if (!host.wifiCredentials(ssid, password)) {
      leave(host, ui::kNoWifi, ui::kFixWifi, ui::kBackToLab, 0);
      return;
    }
    if (host.batteryPresent() && host.batteryPercent() < kLowBatteryExitPercent) {
      leave(host, str::kLowBattery, str::kChargeFirst, ui::kBackToLab, 0);
      return;
    }
    if (host.otaCheckBusy()) {
      leave(host, str::kRadioBusy, str::kUpdateCheckRunning, ui::kBackToLab, 0);
      return;
    }
    log::begin(host.storageReady());
    if (log::loadAccessKey(gSession.accessKey, sizeof(gSession.accessKey)) == log::KeyResult::BadFile) {
      // Someone wanted a key: never fall back to running without one.
      leave(host, str::kBadKey, str::kKeyRule, str::kFixKey, 0);
      return;
    }

    if (!connect(host, ssid, password)) {
      if (!PagerHistory::autoStartOn(host, kModeId)) {
        leave(host, str::kWifiFailed, ssid.c_str(), ui::kBackToLab, 0);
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
    lastCardId_ = 0;
    tapGuard_.screenChanged(startMs);
    lastRenderMs_ = startMs;
    lastOnline_ = false;
    forceRender_ = true;
    imuWatchdog_.reset(imuPresent_, startMs);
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
      if (leaveAfterMs_ > 0 && !exitRequested_ && elapsedMs(nowMs, stageStartMs_) >= leaveAfterMs_) {
        exitRequested_ = true;
        host.requestExit();
      }
      return;
    }
    if (host.batteryPresent() && host.batteryPercent() < kLowBatteryExitPercent) {
      leave(host, str::kLowBattery, ui::kLeaving, "", ui::kProblemNoteMs);
      return;
    }

    Presenter &presenter = gSession.presenter;
    gNet.update(gServer, nowMs);  // runs the HTTP handlers, which stamp with gSession.nowMs
    lab::sound::tick(nowMs);
    pollMotion(host, nowMs);
    presenter.tick(nowMs, lab::clock::epochUtc(), host.readerWpm());
    playCues();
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
    // A card replaced by the next one (a tap clears it, this pass's tick
    // promotes the next) is a new screen too, though the view is Card both times.
    const Message *shownCard = view == View::Card ? presenter.card() : nullptr;
    const uint16_t cardId = shownCard != nullptr ? shownCard->id : 0;
    if (view != lastView_ || cardId != lastCardId_) {
      lastView_ = view;
      lastCardId_ = cardId;
      screenChanged(nowMs);
    }
    if (gNet.online() != lastOnline_) {
      lastOnline_ = gNet.online();
      forceRender_ = true;  // the address / "OFFLINE" must not wait for the next tick
    }
    if (stage_ == Stage::History &&
        (view == View::Ask || view == View::Dark || presenter.cardUrgent() ||
         history_.tick(host, nowMs))) {
      closeStage(nowMs);
    }

    applyLight(host, nowMs);
    drawIfNeeded(host, nowMs);
  }

  void render(Host &host, bool) override {
    if (!entered_) {
      return;
    }
    fullFlush_ = true;  // something else painted: the bands are unknown
    draw(host, millis());
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t) override {
    if (!entered_) {
      return;
    }
    const uint32_t nowMs = millis();
    Presenter &presenter = gSession.presenter;
    if (presenter.faceDown() && stage_ != Stage::Leaving) {
      tracker_.cancel();  // a panel lying on the desk can ghost-touch
      return;
    }
    // The tap you aimed at one screen must not act on the next one: a finger
    // that lands inside the guard is not tracked at all.
    if (event.gesture == Input::Gesture::TouchStart && !tapGuard_.accepts(nowMs)) {
      tracker_.cancel();
      return;
    }
    if (stage_ == Stage::History) {
      onHistoryTouch(host, event, nowMs);
      return;
    }
    if (event.gesture == Input::Gesture::TouchStart) {
      presenter.noteActivity(nowMs);
      tracker_.start(event.x, event.y, nowMs);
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
    if (gesture.isTap && gSession.haveSample) {
      gSession.flip.noteTap(gSession.lastSample.az);  // a tapped screen faces up
    }
    if (stage_ == Stage::Leaving) {
      if (gesture.isTap && !exitRequested_) {
        exitRequested_ = true;  // the notice stays until it is read
        host.requestExit();
      }
      return;
    }
    const View view = presenter.view();
    if (view == View::Idle && gSession.queue.unreadCount() > 0 && core::isDeliberateTap(gesture)) {
      openHistory(host, nowMs);  // "N NEW": the list, on the newest
    } else if (gesture.isTap) {
      presenter.onTap(event.x, nowMs);
    } else if (gesture.isVSwipe && view != View::Ask && view != View::Replay) {
      openHistory(host, nowMs);
    } else {
      presenter.noteActivity(nowMs);
    }
    playCues();
  }

  // BOOT closes the list or stops a replay; otherwise (and PWR always) the
  // Lab's own meaning.
  bool onButton(Host &host, const Input::Event &event, uint32_t) override {
    if (!entered_ || event.gesture != Input::Gesture::ShortPressed ||
        !Input::hasControl(event.controls, Input::InputPrimary)) {
      return false;
    }
    const uint32_t nowMs = millis();
    if (stage_ == Stage::History) {
      gSession.presenter.feedback(core::Cue::Tick);
      closeStage(nowMs);
      playCues();
      return true;
    }
    if (stage_ == Stage::Live && gSession.presenter.cancelReplay(nowMs)) {
      playCues();
      drawIfNeeded(host, nowMs);
      return true;
    }
    return false;
  }

 private:
  void playCues() {
    core::Cue cue;
    while (gSession.presenter.takeCue(cue)) {
      if (cue == core::Cue::Tick || cue == core::Cue::Confirm) {
        lab::sound::clear();  // feedback beats whatever is still sounding
      }
      lab::sound::cue(cue);
    }
  }

  // Joins the network, redrawing "CONNECTING" with 0..3 dots at most once a
  // second while net::connectStation blocks.
  bool connect(Host &host, const String &ssid, const String &password) {
    DisplayManager &display = host.display();
    screens::connecting(display, ssid.c_str(), 0);
    display.canvasFlush();
    uint32_t lastMs = millis();
    int dots = 0;
    const net::WifiProgress progress = [&](int) {
      const uint32_t now = millis();
      if (elapsedMs(now, lastMs) < kConnectRedrawMs) {
        return;
      }
      lastMs = now;
      dots = (dots + 1) % 4;
      screens::connecting(display, ssid.c_str(), dots);
      display.canvasFlush();
    };
    return gNet.connect(ssid, password, progress);
  }

  void draw(Host &host, uint32_t nowMs) {
    DisplayManager &display = host.display();
    switch (stage_) {
      case Stage::Leaving:
        ui::notice(display, leaveHead_, leaveDetail_, leaveAction_, true);
        display.canvasFlush();
        return;
      case Stage::History:
        history_.render(display);
        return;
      case Stage::Live:
      default:
        screens::draw(display, gSession, gNet, nowMs);
        flushChanged(display);
        return;
    }
  }

  // Sends only what changed: the heartbeat dot alone is the header band, the
  // footer rotation alone the footer band, anything else the whole frame.
  void flushChanged(DisplayManager &display) {
    const uint32_t header = hashRows(display, 0, ui::kHeaderBottom);
    const uint32_t body = hashRows(display, ui::kBodyTop, ui::kBodyBottom);
    const uint32_t footer = hashRows(display, ui::kFooterTop, ui::kScreenH);
    const bool headerChanged = header != bandHash_[0];
    const bool bodyChanged = body != bandHash_[1];
    const bool footerChanged = footer != bandHash_[2];
    const bool full = fullFlush_ || bodyChanged || (headerChanged && footerChanged);
    bandHash_[0] = header;
    bandHash_[1] = body;
    bandHash_[2] = footer;
    fullFlush_ = false;
    if (full) {
      display.canvasFlush();
    } else if (headerChanged) {
      display.canvasFlushBand(0, ui::kHeaderBottom);
    } else if (footerChanged) {
      display.canvasFlushBand(ui::kFooterTop, ui::kScreenH);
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

  // Shows why the Pager is closing. afterMs 0: until a tap, or BOOT (the
  // Lab's own Lab list); otherwise it closes itself that much later.
  void leave(Host &host, const char *head, const char *detail, const char *action,
             uint32_t afterMs) {
    Serial.printf("[pager] leaving: %s - %s\n", head, detail);
    stopServices();
    const uint32_t nowMs = millis();
    stage_ = Stage::Leaving;
    stageStartMs_ = nowMs;
    leaveAfterMs_ = afterMs;
    exitRequested_ = false;
    leaveHead_ = head;
    leaveDetail_ = detail;
    leaveAction_ = action;
    if (light_ != Light::Normal) {
      Board::Display::setBacklight(true);
      host.display().setBrightnessPercent(host.userBrightnessPercent());
      light_ = Light::Normal;
    }
    screenChanged(nowMs);
    draw(host, nowMs);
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
    fullFlush_ = true;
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
    const bool raised = gSession.raise.feed(sample.ax, sample.ay, sample.az, sample.tMs);
    if (!gSession.flip.calibrated()) {
      learnZ(host, gSession.flip.learn(sample.az, gSession.raise.lastHighPassG(), sample.tMs));
    }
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
    if (raised) {
      presenter.onRaise(nowMs);
    }
    gSession.lastLongAxisG = longAxisG(sample, host.orientation(), xFlip_);
    presenter.onTilt(gSession.lastLongAxisG, nowMs);
  }

  // The bar lay flat and still for kZLearnMs, the side up it was tapped on.
  void learnZ(Host &host, int8_t sign) {
    if (sign == 0) {
      return;
    }
    if (host.prefs().putChar(kPrefZSign, sign) == 0) {
      Serial.println("[pager] could not save pg_zsign; face-down DND works until the Pager closes");
    }
    gSession.flip.configure(sign);
    Serial.printf("[pager] z sign learned: %d\n", static_cast<int>(sign));
    forceRender_ = true;  // the idle footer stops asking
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
      display.canvasFlush();
      fullFlush_ = true;
      Board::Display::setBacklight(false);
    } else {
      const uint8_t user = host.userBrightnessPercent();
      // Also switches the backlight back on after face-down.
      display.setBrightnessPercent(want == Light::Dim ? std::min(kIdleDimPercent, user) : user);
      forceRender_ = true;
    }
    light_ = want;
  }

  // Changes whenever the view must be redrawn although nothing happened.
  uint32_t animationPhase(View view, uint32_t nowMs) const {
    const Presenter &presenter = gSession.presenter;
    const AskState &ask = gSession.ask;
    switch (view) {
      case View::Replay:
        return static_cast<uint32_t>(presenter.replayIndex(nowMs));
      case View::Card:
        return presenter.cardUrgentPulsing(nowMs) ? nowMs / kUrgentPulseMs : nowMs / kSlowRedrawMs;
      case View::Meters:
        return nowMs / kMeterRedrawMs;  // the sweep; unchanged frames are not sent
      case View::Ask:
        if (presenter.askFlashSide() >= 0) {
          return nowMs / kAskBlinkMs;
        }
        // The tilt fill, only while a tilt is held.
        return ask.pending() && ask.tiltSide() >= 0 ? nowMs / kAskTiltRedrawMs : nowMs / kSlowRedrawMs;
      case View::Dark:
        return 0;
      default:
        return nowMs / kSlowRedrawMs;  // heartbeat, ages, the footer rotation
    }
  }

  void drawIfNeeded(Host &host, uint32_t nowMs) {
    const Presenter &presenter = gSession.presenter;
    const View view = presenter.view();
    if (view == View::Dark || stage_ != Stage::Live) {
      lastRevision_ = presenter.revision();  // the backlight is off / the list is up
      return;
    }
    const uint32_t phase = animationPhase(view, nowMs);
    const bool phaseChanged = phase != lastPhase_;
    if (!forceRender_ && presenter.revision() == lastRevision_ && !phaseChanged) {
      return;
    }
    // A flood of requests must not turn into a flood of 35 ms flushes.
    if (!forceRender_ && !phaseChanged && elapsedMs(nowMs, lastRenderMs_) < kMinRenderGapMs) {
      return;
    }
    if (forceRender_) {
      fullFlush_ = true;
    }
    forceRender_ = false;
    lastRevision_ = presenter.revision();
    lastPhase_ = phase;
    lastRenderMs_ = nowMs;
    draw(host, nowMs);
  }

  // --- History / options -----------------------------------------------------

  void openHistory(Host &host, uint32_t nowMs) {
    history_.open(host, gSession, kModeId, nowMs);
    stage_ = Stage::History;
    screenChanged(nowMs);
    history_.render(host.display());
  }

  void onHistoryTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
    const PagerHistory::Result result = history_.onTouch(host, gSession, event, nowMs);
    if (result == PagerHistory::Result::Replay) {
      gSession.presenter.replayFromHistory(history_.replayId(), nowMs);
      closeStage(nowMs);
    } else if (result == PagerHistory::Result::Close) {
      closeStage(nowMs);
    }
    playCues();
  }

  bool entered_ = false;
  bool exitRequested_ = false;
  Stage stage_ = Stage::Live;
  uint32_t stageStartMs_ = 0;
  uint32_t leaveAfterMs_ = 0;
  String leaveHead_;
  String leaveDetail_;
  String leaveAction_;
  Light light_ = Light::Normal;
  bool syncPending_ = false;
  bool xFlip_ = false;
  bool imuPresent_ = false;  // the sensor answered at entry
  SampleWatchdog imuWatchdog_;

  core::TouchTracker tracker_;
  core::TapGuard tapGuard_;
  View lastView_ = View::Idle;
  uint16_t lastCardId_ = 0;  // the card on screen, 0 = none
  PagerHistory history_;

  bool forceRender_ = false;
  bool fullFlush_ = true;
  bool lastOnline_ = false;
  uint32_t lastRevision_ = 0;
  uint32_t lastPhase_ = 0;
  uint32_t lastRenderMs_ = 0;
  uint32_t bandHash_[3] = {};
};

}  // namespace

Mode &pagerMode() {
  static PagerMode mode;
  return mode;
}

}  // namespace lab
