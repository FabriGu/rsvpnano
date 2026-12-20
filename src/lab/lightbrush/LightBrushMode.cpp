// Lab > Light Brush: a light-painting wand. Stand the bar upright, sweep it
// past a camera on a long exposure, and the picture (text, a book line or a
// pattern) is played one column at a time through a thin lit slit.
//
// This file is the state machine. The decisions live in core/ (host-tested),
// the setup screen's words in LightBrushMenu, the drawing in LightBrushSlit.
// See docs/lab/light-brush.md.
//
//   SETUP -> (PAINT row) -> COUNTDOWN -> READY/PAINT -> DONE -> re-arm
//
// While armed the screen is black except for the slit, touch is ignored and
// every button is consumed (BOOT or PWR tap: back to SETUP). On the setup
// screen no run is live, so the buttons keep their Lab meaning (BOOT tap:
// Lab list).
#include "display/DisplayManager.h"
#include "lab/LabListMenu.h"
#include "lab/LabModes.h"
#include "lab/core/MotionMath.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/lightbrush/LightBrushMenu.h"
#include "lab/lightbrush/LightBrushSettings.h"
#include "lab/lightbrush/LightBrushSlit.h"
#include "lab/lightbrush/core/ColumnPacer.h"
#include "lab/lightbrush/core/LightBrushTuning.h"
#include "lab/lightbrush/core/PaintPlan.h"
#include "lab/lightbrush/core/Patterns.h"
#include "lab/lightbrush/core/SlitLayout.h"
#include "lab/lightbrush/core/SweepTracker.h"
#include "lab/lightbrush/core/TextStrip.h"

namespace lab {

namespace {

using namespace lab::lightbrush;

class LightBrushMode final : public Mode {
 public:
  const char *id() const override { return "lightbrush"; }
  const char *label() const override { return "Light Brush"; }
  bool keepAwake() const override { return armed(); }

  void enter(Host &host, uint32_t) override {
    settings_.load(host.prefs());
    axisFlip_ = host.prefs().getBool(kPrefAxisFlip, false);
    MotionSensor &sensor = MotionSensor::instance();
    imuOk_ = sensor.begin();
    // Left on while the mode is open: the setup screen has to say whether gyro
    // pace is possible, and a warm gyro has a steadier bias.
    gyroOk_ = imuOk_ && sensor.enableGyro();
    if (!gyroOk_) {
      Serial.println("[lab-brush] gyro unavailable: timed pace only");
    }
    phase_ = Phase::Setup;
    advancedPage_ = false;
    notice_ = "";
    hasStats_ = false;
    soundFailed_ = false;
    entered_ = true;
    rebuildMenu(host, RowPaint);
  }

  // The single cleanup; safe to call twice.
  void exit(Host &host) override {
    if (!entered_) {
      return;
    }
    entered_ = false;
    phase_ = Phase::Setup;
    MotionSensor::instance().disableGyro();
    sound::end();
    host.display().setBrightnessPercent(host.userBrightnessPercent());
  }

  void update(Host &host, uint32_t) override {
    // millis(), not the loop's timestamp: arming blocks for a while (gyro
    // settle, a full black frame) and every timer here starts after that.
    const uint32_t now = millis();
    sound::tick(now);
    if (!armed()) {
      finishCues(now);
      return;
    }

    // update() is not called while a notice (low battery) is on screen. Coming
    // back from that is not a sensor fault and not a sweep: count down again.
    const bool loopStalled = now - lastUpdateMs_ > kLoopStallMs;
    lastUpdateMs_ = now;
    if (loopStalled) {
      lastGyroSampleMs_ = now;
      slit_.blackScreen(host.display());
      onSlit_ = SlitCommand();
      startCountdown(now);
      return;
    }

    pollMotion(now);
    if (plan_.pace == Pace::Gyro && now - lastGyroSampleMs_ > kSampleStaleMs) {
      Serial.println("[lab-brush] no gyro sample for 500 ms while armed");
      failArmed(host, kNoticeImuStopped);
      return;
    }
    switch (phase_) {
      case Phase::Countdown: updateCountdown(host, now); break;
      case Phase::Sweep: updateSweep(host, now); break;
      case Phase::Rearm: updateRearm(host, now); break;
      case Phase::Setup: break;
    }
  }

  void render(Host &host, bool full) override {
    if (!armed()) {
      menu_.render(host.display());
      return;
    }
    // Armed: black only, never chrome. Whatever painted over the screen also
    // wiped the slit, so it is drawn again on the next loop.
    if (full) {
      slit_.blackScreen(host.display());
      onSlit_ = SlitCommand();
      flashOn_ = false;
    }
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (armed()) {
      return;  // a hand on the glass is how the bar is held
    }
    const ListMenu::Action action = menu_.onTouch(event, nowMs);
    if (action == ListMenu::Action::Moved) {
      menu_.render(host.display());
    } else if (action == ListMenu::Action::Selected && event.gesture == Input::Gesture::Tapped) {
      // A quick tap only (Input's own rule: 300 ms, 20 px). ListMenu also
      // calls a finger that rested and lifted a tap, and this bar is held by
      // its screen: back on this page after a run, shifting the grip must not
      // start another run or change a setting.
      if (advancedPage_) {
        selectAdvanced(host);
      } else {
        selectMain(host);
      }
    }
  }

  bool onButton(Host &host, const Input::Event &event, uint32_t) override {
    const bool boot = Input::hasControl(event.controls, Input::InputPrimary);
    const bool power = Input::hasControl(event.controls, Input::InputPower);
    const bool tap = event.gesture == Input::Gesture::ShortPressed;
    if (armed()) {
      // Everything is consumed so a grip cannot drop the bar into standby
      // mid-sweep (BOOT hold and triple tap are swallowed).
      if (tap && (boot || power)) {
        leaveArmed(host, "", false);
      }
      return true;
    }
    // Setup screen: no run is live, so nothing is consumed and BOOT tap goes
    // back to the Lab list as in every other mode. Only the PAINT row arms.
    return false;
  }

  void onTextEntry(Host &host, const String &value, bool committed) override {
    if (!committed) {
      return;
    }
    char clean[kMaxTextChars + 1];
    if (normaliseText(value.c_str(), clean, sizeof(clean)) == 0) {
      notice_ = kNoticeTextEmpty;
    } else {
      settings_.text = clean;
      notice_ = "";
      bool saved = saveText(host.prefs(), settings_.text);
      if (settings_.source != Source::Text) {
        // Typing a text means wanting to paint it.
        settings_.source = Source::Text;
        saved = saveChoice(host.prefs(), kPrefSource, static_cast<uint8_t>(settings_.source)) && saved;
      }
      if (!saved) {
        notice_ = kNoticeNotSaved;
      }
    }
    rebuildMenu(host, RowText);  // the framework repaints on the next loop
  }

 private:
  enum class Phase : uint8_t { Setup, Countdown, Sweep, Rearm };

  bool armed() const { return phase_ != Phase::Setup; }

  // --- Setup screen --------------------------------------------------------

  size_t paintTextLength(Host &host) const {
    char clean[kMaxTextChars + 1];
    const String &text = settings_.source == Source::BookLine ? host.reader().sentence : settings_.text;
    return normaliseText(text.c_str(), clean, sizeof(clean));
  }

  PacePlan currentPlan(Host &host) const {
    return planPace(settings_.pace, settings_.source, paintTextLength(host), gyroOk_);
  }

  void rebuildMenu(Host &host, size_t selected) {
    if (advancedPage_) {
      menu_.setItems(advancedRows(settings_), selected);
      return;
    }
    SetupView view;
    view.plan = currentPlan(host);
    view.gyroOk = gyroOk_;
    view.soundFailed = soundFailed_;
    if (settings_.source == Source::BookLine) {
      char preview[kMaxTextChars + 1];
      normaliseText(host.reader().sentence.c_str(), preview, sizeof(preview));
      view.bookPreview = preview;
    }
    view.status = statusLine(notice_, hasStats_, stats_);
    menu_.setItems(mainRows(settings_, view), selected);
  }

  void refresh(Host &host) {
    rebuildMenu(host, menu_.selected());
    menu_.render(host.display());
  }

  void selectMain(Host &host) {
    Preferences &prefs = host.prefs();
    bool saved = true;
    switch (menu_.selected()) {
      case RowPaint:
        arm(host);
        return;
      case RowText:
        if (!host.requestTextEntry("Light Brush", "Text to paint", settings_.text, kMaxTextChars)) {
          notice_ = kNoticeNoKeyboard;
          refresh(host);
        }
        return;
      case RowSource:
        settings_.source = static_cast<Source>((static_cast<uint8_t>(settings_.source) + 1) %
                                               static_cast<uint8_t>(Source::Count));
        saved = saveChoice(prefs, kPrefSource, static_cast<uint8_t>(settings_.source));
        break;
      case RowPace: {
        const PaceReason reason = currentPlan(host).reason;
        if (reason == PaceReason::LongText || reason == PaceReason::BookLine) {
          return;  // forced; the row says why
        }
        settings_.pace = nextPace(settings_.pace, gyroOk_);
        saved = saveChoice(prefs, kPrefPace, static_cast<uint8_t>(settings_.pace));
        break;
      }
      case RowAdvanced:
        advancedPage_ = true;
        rebuildMenu(host, AdvSlit);
        menu_.render(host.display());
        return;
      case RowBack:
        host.requestExit();
        return;
      case RowStatus:
      default:
        return;
    }
    notice_ = saved ? "" : kNoticeNotSaved;
    refresh(host);
  }

  void selectAdvanced(Host &host) {
    const size_t row = menu_.selected();
    if (row >= AdvBack) {
      advancedPage_ = false;
      rebuildMenu(host, RowAdvanced);
      menu_.render(host.display());
      return;
    }
    if (!toggleAdvanced(settings_, host.prefs(), row)) {
      // The change still applies until power off; say that it was not kept.
      notice_ = kNoticeNotSaved;
      advancedPage_ = false;
      rebuildMenu(host, RowStatus);
      menu_.render(host.display());
      return;
    }
    refresh(host);
  }

  // --- Arming --------------------------------------------------------------

  bool buildStrip(Host &host) {
    switch (settings_.source) {
      case Source::Rainbow:
        makeRainbow(strip_);
        return true;
      case Source::Comet:
        makeComet(strip_, micros() | 1u);
        return true;
      case Source::TestCard:
        makeTestCard(strip_);
        return true;
      case Source::BookLine:
      case Source::Text:
      default: {
        const bool book = settings_.source == Source::BookLine;
        const String &text = book ? host.reader().sentence : settings_.text;
        if (rasteriseText(text.c_str(), &DisplayManager::tinyGlyphRows, kWhite, strip_) == 0) {
          notice_ = book ? kNoticeNoBookLine : kNoticeNoText;
          return false;
        }
        if (settings_.rainbow) {
          colourByColumn(strip_);
        }
        return true;
      }
    }
  }

  void arm(Host &host) {
    if (armed()) {
      return;
    }
    notice_ = "";
    advancedPage_ = false;
    if (!buildStrip(host)) {
      rebuildMenu(host, RowStatus);
      menu_.render(host.display());
      return;
    }

    MotionSensor &sensor = MotionSensor::instance();
    imuOk_ = sensor.begin();
    const bool wantedGyro = currentPlan(host).pace == Pace::Gyro;
    // "Enable the gyro if needed": a no-op when it is still on from enter(),
    // a fresh start when something reset the chip in between, and another
    // try (about 250 ms) when it did not start before, so one bad read at
    // enter() does not mean timed pace until the mode is reopened.
    gyroOk_ = imuOk_ && sensor.enableGyro();
    plan_ = currentPlan(host);
    if (wantedGyro && !gyroOk_) {
      // Never paint a gyro pass without a gyro: say so and let the next PAINT
      // run timed.
      notice_ = kNoticeNoGyro;
      Serial.println("[lab-brush] gyro refused at arm: timed pace only");
      rebuildMenu(host, RowStatus);
      menu_.render(host.display());
      return;
    }

    soundFailed_ = !sound::begin();
    if (soundFailed_) {
      Serial.println("[lab-brush] speaker unavailable: countdown is the red flashes only");
    }
    DisplayManager &display = host.display();
    display.setBrightnessPercent(100);  // once; never changed per column
    applyLayout();
    slit_.blackScreen(display);
    onSlit_ = SlitCommand();

    passes_ = 0;
    requiredDirection_ = 0;
    haveSample_ = false;
    cuesIdle_ = false;
    gravity_.reset();
    Serial.printf("[lab-brush] armed source=%s pace=%s cols=%d sweep=%d slit=%d\n", sourceLabel(settings_.source),
                  paceLabel(plan_.pace), strip_.columns, static_cast<int>(settings_.sweepDeg()),
                  settings_.slitPx());
    const uint32_t now = millis();
    lastGyroSampleMs_ = now;
    lastUpdateMs_ = now;
    startCountdown(now);
  }

  // Back to the setup screen from any armed state.
  void leaveArmed(Host &host, const char *notice, bool letCuesFinish) {
    phase_ = Phase::Setup;
    notice_ = notice;
    if (!letCuesFinish) {
      sound::clear();
      sound::end();
    }
    host.display().setBrightnessPercent(host.userBrightnessPercent());
    advancedPage_ = false;
    rebuildMenu(host, notice_.isEmpty() ? static_cast<size_t>(RowPaint) : static_cast<size_t>(RowStatus));
    menu_.render(host.display());
  }

  // A run that ends in a fault has to be heard: the screen with the reason on
  // it faces the camera, not the person holding the bar.
  void failArmed(Host &host, const char *notice) {
    // Queued behind whatever cue is still playing; no clear(), which would
    // drop this note too.
    sound::note(kErrorHz, kErrorNoteMs, kErrorAmp, core::Wave::Square);
    leaveArmed(host, notice, true);
  }

  // On the setup screen with the last cues still playing: stop the audio
  // engine once they are out of the speaker, not merely rendered.
  void finishCues(uint32_t now) {
    if (!sound::active() || !sound::idle()) {
      cuesIdle_ = false;
      return;
    }
    if (!cuesIdle_) {
      cuesIdle_ = true;
      cuesIdleSinceMs_ = now;
    } else if (now - cuesIdleSinceMs_ >= kCueTailMs) {
      cuesIdle_ = false;
      sound::end();
    }
  }

  void startCountdown(uint32_t now) {
    phase_ = Phase::Countdown;
    countdownStartMs_ = now;
    beepsDone_ = 0;
    flashOn_ = false;
    stillness_.reset(kBiasWindowMs);
  }

  // --- Motion --------------------------------------------------------------

  void pollMotion(uint32_t now) {
    if (!imuOk_) {
      return;
    }
    MotionSample sample;
    if (!MotionSensor::instance().poll(now, sample)) {
      return;
    }
    const float dtMs = haveSample_ ? static_cast<float>(sample.tMs - lastSampleMs_) : 0.0f;
    lastSampleMs_ = sample.tMs;
    haveSample_ = true;
    gravity_.update(sample.ax, sample.ay, sample.az, dtMs, kGravityTauMs);
    if (!sample.hasGyro) {
      return;
    }
    lastGyroSampleMs_ = sample.tMs;
    stillness_.feed(sample.gx, sample.gy, sample.gz, sample.tMs);
    if (phase_ == Phase::Sweep) {
      tracker_.feedGyro(sample.gx, sample.gy, sample.gz, sample.tUs);
    }
  }

  bool gravityUsable() const {
    const float g = core::length(gravity_.value());
    return gravity_.primed() && g >= kGravityMinG && g <= kGravityMaxG;
  }

  // Which end is up decides where image row 0 goes. Taken when the countdown
  // ends (the bar is in its painting pose then, unlike at the PAINT tap).
  void senseTopEnd(Host &host) {
    if (gravity_.primed()) {
      MotionSample sample;
      sample.ax = gravity_.value().x;
      sample.ay = gravity_.value().y;
      sample.az = gravity_.value().z;
      sensedTopAtHighX_ = senseTopAtHighX(longAxisG(sample, host.orientation(), axisFlip_), sensedTopAtHighX_);
    }
    applyLayout();
  }

  // lb_flip swaps whatever the sensor (or the last known end) says.
  void applyLayout() { slit_.configure(settings_.slitPx(), sensedTopAtHighX_ != settings_.flip, settings_.grip); }

  // --- Armed states --------------------------------------------------------

  void updateCountdown(Host &host, uint32_t now) {
    DisplayManager &display = host.display();
    const uint32_t elapsed = now - countdownStartMs_;
    if (flashOn_ && now - flashStartMs_ >= kCountdownFlashMs) {
      slit_.solid(display, kBlack);
      flashOn_ = false;
    }
    if (beepsDone_ < kCountdownBeeps) {
      if (elapsed >= beepsDone_ * kCountdownIntervalMs) {
        sound::note(kCountdownHz, kCountdownNoteMs);
        // The same beat for the eye, so it works with no speaker.
        slit_.solid(display, kCountdownFlashColor);
        flashOn_ = true;
        flashStartMs_ = millis();
        ++beepsDone_;
      }
      return;
    }
    const uint32_t countdownMs = kCountdownBeeps * kCountdownIntervalMs;
    if (elapsed < countdownMs || flashOn_) {
      return;
    }

    if (plan_.pace == Pace::Gyro) {
      // Bias is mandatory: wait for stillness, then give up. Never zero bias.
      if (!stillness_.still() || !gravityUsable()) {
        if (elapsed >= countdownMs + kBiasRetryMs) {
          Serial.printf("[lab-brush] bias not captured: spread %.1f dps, drift %.1f dps over %d samples\n",
                        stillness_.spreadDps(), stillness_.driftDps(), stillness_.count());
          failArmed(host, kNoticeHoldStill);
        }
        return;
      }
      bias_ = stillness_.mean();
      gravityUnit_ = core::normalized(gravity_.value());
    }
    senseTopEnd(host);
    startSweep();
  }

  SweepParams sweepParams() const {
    SweepParams params;
    params.columns = strip_.columns;
    params.sweepDeg = settings_.sweepDeg();
    params.mirror = settings_.mirror;
    params.requiredDirection = requiredDirection_;  // 0 on the first pass
    return params;
  }

  // READY: the go note, then the tracker waits for the sweep (gyro) or starts
  // painting at once (timed).
  void startSweep() {
    sound::note(kReadyHz, kReadyNoteMs);
    readyUs_ = micros();
    if (isTimed(plan_.pace)) {
      tracker_.beginTimed(sweepParams(), timedDurationMs(plan_.pace), readyUs_);
    } else {
      tracker_.beginGyro(sweepParams(), bias_, gravityUnit_, readyUs_);
    }
    pacer_.reset();
    maxFlushUs_ = 0;
    phase_ = Phase::Sweep;
  }

  void updateSweep(Host &host, uint32_t now) {
    const uint32_t nowUs = micros();
    tracker_.tick(nowUs);
    if (tracker_.finished()) {
      finishPass(host, now);
      return;
    }
    // Columns are never queued: whatever column the angle is on when a redraw
    // is due is the one that is drawn.
    const SlitCommand command = tracker_.command();
    if (command != onSlit_ && pacer_.due(nowUs)) {
      const uint32_t startUs = micros();
      slit_.column(host.display(), strip_, command);
      const uint32_t flushUs = micros() - startUs;
      pacer_.shown(startUs, flushUs);
      tracker_.noteShown(command);
      onSlit_ = command;
      maxFlushUs_ = flushUs > maxFlushUs_ ? flushUs : maxFlushUs_;
    }
  }

  void finishPass(Host &host, uint32_t now) {
    slit_.solid(host.display(), kBlack);
    onSlit_ = SlitCommand();
    const SweepState state = tracker_.state();
    if (state == SweepState::FalseStart) {
      // A twitch, not a sweep: wait for the real one, without a cue. The arm
      // timeout still counts from READY, so a bar that keeps being jolted
      // (carried about, put in a bag) cannot stay armed at full backlight.
      tracker_.beginGyro(sweepParams(), bias_, gravityUnit_, readyUs_);
      pacer_.reset();
      return;
    }

    sound::note(kDoneHz, kDoneNoteMs);
    sound::rest(kDoneGapMs);
    sound::note(kDoneHz, kDoneNoteMs);
    if (state == SweepState::TimedOut) {
      Serial.println("[lab-brush] no sweep before the arm timeout");
      // After a painted pass the status row keeps that pass's numbers.
      leaveArmed(host, passes_ > 0 ? "" : kNoticeNoSweep, true);
      return;
    }

    stats_ = tracker_.stats();
    hasStats_ = true;
    ++passes_;
    if (!stats_.timed && stats_.direction != 0) {
      requiredDirection_ = stats_.direction;  // repeat takes go the same way
    }
    // The one line per pass (nothing is printed while painting).
    Serial.printf("[lab-brush] pass %u: %s %lu ms %d deg %d/%d cols dir %+d flush %lu us imu %d Hz\n",
                  static_cast<unsigned>(passes_), state == SweepState::Completed ? "done" : "stalled",
                  static_cast<unsigned long>(stats_.durationMs), static_cast<int>(stats_.sweptDeg + 0.5f),
                  stats_.columnsShown, stats_.columns, stats_.direction, static_cast<unsigned long>(maxFlushUs_),
                  static_cast<int>(MotionSensor::instance().measuredRateHz() + 0.5f));

    if (stats_.timed && passes_ >= kTimedMaxPasses) {
      leaveArmed(host, "", true);
      return;
    }
    phase_ = Phase::Rearm;
    rearmStartMs_ = now;
    stillness_.reset(kRearmStillMs);
  }

  // After a pass. Timed pace needs no bias, so it needs no stillness: a short
  // wait, then a fresh countdown (the warning it needs because it starts by
  // the clock), the same with or without a gyro. Gyro pace waits until the bar
  // is held still again, takes a new bias and goes straight back to READY.
  void updateRearm(Host &host, uint32_t now) {
    const uint32_t waited = now - rearmStartMs_;
    if (plan_.pace != Pace::Gyro) {
      if (waited >= kRearmStillMs) {
        startCountdown(now);
      }
      return;
    }
    if (!stillness_.still() || !gravityUsable()) {
      if (waited >= kArmTimeoutMs) {
        Serial.printf("[lab-brush] not still for a repeat take: spread %.1f dps, drift %.1f dps\n",
                      stillness_.spreadDps(), stillness_.driftDps());
        failArmed(host, kNoticeNotRested);
      }
      return;
    }
    bias_ = stillness_.mean();
    gravityUnit_ = core::normalized(gravity_.value());
    senseTopEnd(host);
    startSweep();
  }

  // --- State ---------------------------------------------------------------

  Settings settings_;
  ListMenu menu_;
  Phase phase_ = Phase::Setup;
  bool entered_ = false;
  bool advancedPage_ = false;
  bool imuOk_ = false;
  bool gyroOk_ = false;
  bool soundFailed_ = false;
  bool axisFlip_ = false;
  String notice_;

  Strip strip_;
  PacePlan plan_;
  SweepTracker tracker_;
  StillnessWindow stillness_;
  ColumnPacer pacer_;
  core::GravityFilter gravity_;
  core::Vec3 bias_;
  core::Vec3 gravityUnit_;
  SweepStats stats_;
  bool hasStats_ = false;
  uint8_t passes_ = 0;
  int requiredDirection_ = 0;
  bool sensedTopAtHighX_ = false;  // last known top end, before lb_flip

  uint32_t countdownStartMs_ = 0;
  uint32_t flashStartMs_ = 0;
  uint32_t rearmStartMs_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastGyroSampleMs_ = 0;
  uint32_t lastUpdateMs_ = 0;
  uint32_t maxFlushUs_ = 0;
  uint32_t readyUs_ = 0;         // micros() at READY: the arm timeout counts from here
  uint32_t cuesIdleSinceMs_ = 0;
  bool cuesIdle_ = false;        // the cues were all rendered at cuesIdleSinceMs_
  uint8_t beepsDone_ = 0;
  bool flashOn_ = false;
  bool haveSample_ = false;

  SlitPainter slit_;
  SlitCommand onSlit_;  // what the slit shows now
};

}  // namespace

Mode &lightBrushMode() {
  static LightBrushMode mode;
  return mode;
}

}  // namespace lab
