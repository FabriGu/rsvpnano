// Lab > Light Brush (docs/lab/light-brush.md): the phase machine only. Logic in
// core/ (host-tested), screens in LightBrushScreen, IMU in LightBrushMotion,
// slit and backlight in LightBrushSlit.
//   SETUP (swipe: source, swipe up: OPTIONS, tap: arm)
//     -> COUNTDOWN -> READY (wait, paint) -> REARM -> READY ... -> SETUP
// Armed: black but for the slit, touch ignored, every button consumed (BOOT
// or PWR tap: back to SETUP). On SETUP the buttons keep their Lab meaning.
#include <cmath>

#include "display/DisplayManager.h"
#include "lab/LabListMenu.h"
#include "lab/LabModes.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/lightbrush/LightBrushMotion.h"
#include "lab/lightbrush/LightBrushScreen.h"
#include "lab/lightbrush/LightBrushSettings.h"
#include "lab/lightbrush/LightBrushSlit.h"
#include "lab/lightbrush/core/PaintPlan.h"
#include "lab/lightbrush/core/Patterns.h"
#include "lab/lightbrush/core/ResultLine.h"
#include "lab/lightbrush/core/SweepTracker.h"
#include "lab/ui/LabUi.h"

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
    imuAxisFlip_ = host.prefs().getBool(kPrefAxisFlip, false);
    // Left on while open: setup shows the pace, and a warm gyro is steadier.
    setup_ = SetupView();
    setup_.settings = &settings_;
    setup_.strip = &strip_;
    setup_.gyroOk = BrushMotion::startGyro(imuOk_);
    if (!setup_.gyroOk) {
      Serial.println("[lab-brush] gyro unavailable: timed pace only");
    }
    setup_.soundOk = sound::begin();  // here, so the no-speaker note shows at once
    if (!setup_.soundOk) {
      Serial.println("[lab-brush] speaker unavailable: watch the flashes");
    }
    phase_ = Phase::Setup;
    buildStrip();
    touch_.cancel();
    tapGuard_.screenChanged(millis());  // the framework renders next
  }

  // The single cleanup; every step is safe to repeat.
  void exit(Host &host) override {
    phase_ = Phase::Setup;
    MotionSensor::instance().disableGyro();
    sound::end();
    host.display().setBrightnessPercent(host.userBrightnessPercent());
  }

  void update(Host &host, uint32_t) override {
    // millis(), not the loop's timestamp: arming blocks for a black frame.
    const uint32_t now = millis();
    sound::tick(now);
    if (!armed()) {
      updateSetupChrome(host, now);
      return;
    }
    // No update() during a notice (low battery): no fault, no sweep, recount.
    const bool loopStalled = now - lastUpdateMs_ > kLoopStallMs;
    lastUpdateMs_ = now;
    if (loopStalled) {
      motion_.markFresh(now);
      slit_.blackScreen(host.display());
      startCountdown(now);
      return;
    }
    MotionSample sample;
    if (imuOk_ && motion_.poll(now, sample) && phase_ == Phase::Ready) {
      tracker_.feedGyro(sample.gx, sample.gy, sample.gz, sample.tUs);
    }
    if (plan_.pace == Pace::Gyro && motion_.gyroStale(now)) {
      Serial.println("[lab-brush] no gyro sample for 500 ms while armed");
      failArmed(host, kProblemImuStopped);
      return;
    }
    switch (phase_) {
      case Phase::Countdown: updateCountdown(host, now); break;
      case Phase::Ready: updateSweep(host, now); break;
      case Phase::Rearm: updateRearm(host, now); break;
      default: break;
    }
    if (armed()) {
      const bool ready = phase_ == Phase::Ready;
      const bool lit = ready && tracker_.painting() && !tracker_.darkLeadIn(micros());
      slit_.backlight(host.display(),
                      backlightFor(phase_ == Phase::Countdown, lit, ready && tracker_.startCandidate()));
    }
  }

  void render(Host &host, bool full) override {
    DisplayManager &display = host.display();
    if (phase_ == Phase::Setup) {
      drawSetup(display, setup_, millis());
      display.canvasFlush();
    } else if (phase_ == Phase::Options) {
      menu_.render(display);
    } else if (full) {
      // Armed: black only; the slit is drawn again on the next loop.
      slit_.blackScreen(display);
      countdown_.forgetFlash();
    }
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (armed()) {
      return;  // a hand on the glass is how the bar is held
    }
    const bool options = phase_ == Phase::Options;
    const ListMenu::Action action = options ? menu_.onTouch(event, nowMs) : ListMenu::Action::None;
    core::TouchGesture gesture;
    if (!touchReleased(touch_, event, nowMs, gesture)) {
      return;
    }
    // Held by its glass: only a quick tap, well after a screen change, acts.
    const bool deliberate = core::isDeliberateTap(gesture) && tapGuard_.accepts(nowMs);
    if (options && action == ListMenu::Action::Moved) {
      cue(core::Cue::Tick);
      menu_.render(host.display());
    } else if (options) {
      if (action == ListMenu::Action::Selected && deliberate) {
        selectOption(host);
      }
    } else if (gesture.isHSwipe) {
      nextSource(host, gesture.dx < 0 ? 1 : -1);
    } else if (gesture.isVSwipe) {
      phase_ = Phase::Options;
      menu_.setItems(optionRows(settings_, plan()), OptText);
      refresh(host);
    } else if (deliberate) {
      arm(host);
    }
  }

  bool onButton(Host &host, const Input::Event &event, uint32_t) override {
    const bool boot = Input::hasControl(event.controls, Input::InputPrimary);
    const bool power = Input::hasControl(event.controls, Input::InputPower);
    const bool tap = event.gesture == Input::Gesture::ShortPressed;
    if (armed()) {
      // All consumed, so a grip cannot send the bar to standby mid-sweep.
      if (tap && (boot || power)) {
        cue(core::Cue::Tick);  // abort
        leaveArmed(host);
      }
      return true;
    }
    if (phase_ == Phase::Options && tap && boot) {
      showSetup(host);
      return true;
    }
    return false;  // setup: BOOT tap is the Lab list, PWR tap the main menu
  }

  void onTextEntry(Host &host, const String &value, bool committed) override {
    // Either way a new screen: the framework repaints it on the next loop.
    const uint32_t now = millis();
    tapGuard_.screenChanged(now);
    touch_.cancel();
    if (!committed) {
      return;  // back on the options list
    }
    const TextResult result = applyText(settings_, host.prefs(), value);
    if (result != TextResult::Saved) {
      setNote(setup_, result == TextResult::Empty ? kNoteEmptyText : kNoteNotSaved,
              result == TextResult::NotSaved, now);
    }
    buildStrip();
    phase_ = Phase::Setup;
  }

 private:
  enum class Phase : uint8_t { Setup, Options, Countdown, Ready, Rearm };

  bool armed() const { return phase_ != Phase::Setup && phase_ != Phase::Options; }
  PacePlan plan() const { return planPace(settings_.pace, setup_.gyroOk); }

  // Fresh feedback only: drop anything still queued first.
  static void cue(core::Cue c) {
    sound::clear();
    sound::cue(c);
  }

  // One full repaint per screen change.
  void refresh(Host &host) {
    tapGuard_.screenChanged(millis());
    touch_.cancel();
    render(host, true);
  }

  void showSetup(Host &host) {
    phase_ = Phase::Setup;
    refresh(host);
  }

  void updateSetupChrome(Host &host, uint32_t now) {
    if (phase_ != Phase::Setup) {
      return;
    }
    const uint8_t bands = updateSetupTimers(host.display(), setup_, now);
    if ((bands & kBandHeader) != 0) {
      host.display().canvasFlushBand(0, ui::kHeaderBottom);
    }
    if ((bands & kBandFooter) != 0) {
      host.display().canvasFlushBand(ui::kFooterTop, ui::kScreenH);
    }
  }

  // What you see is what paints: built on source, text or colour changes only.
  void buildStrip() {
    lightbrush::buildStrip(settings_.source, settings_.text.c_str(), settings_.rainbow,
                           &DisplayManager::tinyGlyphRows, micros() | 1u, strip_);
  }

  void nextSource(Host &host, int step) {
    cue(core::Cue::Tick);
    if (!stepSource(settings_, host.prefs(), step)) {
      setNote(setup_, kNoteNotSaved, true, millis());
    }
    buildStrip();
    drawSetupBody(host.display(), setup_);
    drawSetupFooter(host.display(), setup_);
    host.display().canvasFlushBand(ui::kBodyTop, ui::kScreenH);
  }

  void selectOption(Host &host) {
    const size_t row = menu_.selected();
    const OptionResult result = applyOption(settings_, host.prefs(), row, setup_.gyroOk);
    if (row == OptColor) {
      buildStrip();
    }
    switch (result) {
      case OptionResult::EditText:
        if (!host.requestTextEntry("Light Brush", "Text to paint", settings_.text, kMaxTextChars)) {
          setNote(setup_, kNoteKeyboardFailed, true, millis());
          showSetup(host);
        }
        return;
      case OptionResult::Refused: cue(core::Cue::Refused); return;
      case OptionResult::Back: showSetup(host); return;
      case OptionResult::NotSaved:  // it still applies until power off
        setNote(setup_, kNoteNotSaved, true, millis());
        showSetup(host);
        return;
      case OptionResult::Changed:
        cue(core::Cue::Confirm);
        menu_.setItems(optionRows(settings_, plan()), row);
        menu_.render(host.display());
        return;
    }
  }

  void arm(Host &host) {
    if (strip_.columns == 0) {
      cue(core::Cue::Refused);
      return;
    }
    // Restarts a reset chip; a missing gyro stays missing (WYSIWYG pace).
    const bool hadGyro = setup_.gyroOk;
    setup_.gyroOk = hadGyro && BrushMotion::startGyro(imuOk_);
    // Refused only when the take needed it; a chosen Timed pace goes ahead.
    if (hadGyro && !setup_.gyroOk && settings_.pace == Pace::Gyro) {
      Serial.println("[lab-brush] gyro refused at arm: timed pace only");
      cue(core::Cue::Refused);
      refresh(host);  // now says NO GYRO and TIMED
      return;
    }
    plan_ = plan();
    setup_.problem = nullptr;
    setup_.note = nullptr;
    passes_ = 0;
    requiredDirection_ = 0;
    slit_.configure(settings_.slitPx(), sensedTopAtHighX_ != settings_.flip);
    slit_.forgetBacklight();
    const uint32_t now = millis();
    motion_.reset(now);
    lastUpdateMs_ = now;
    logArm(settings_, plan_, strip_.columns);
    startCountdown(now);
    refresh(host);  // the black frame
  }

  void leaveArmed(Host &host) {
    host.display().setBrightnessPercent(host.userBrightnessPercent());
    showSetup(host);
  }

  // Heard, since the reason on screen faces the camera. Queued, not cleared.
  void failArmed(Host &host, const char *problem) {
    sound::cue(core::Cue::Error);
    setup_.problem = problem;
    leaveArmed(host);
  }

  void startCountdown(uint32_t now) {
    phase_ = Phase::Countdown;
    countdown_.start(now);
    motion_.restartStillness(kBiasWindowMs);
  }

  void updateCountdown(Host &host, uint32_t now) {
    if (!countdown_.update(host.display(), slit_, now)) {
      return;
    }
    if (readyToLatch()) {
      latchAndGo(host);
    } else if (countdown_.elapsedMs(now) >= kCountdownMs + kBiasRetryMs) {
      motion_.logStillness("bias not captured");  // never a zero-bias fallback
      failArmed(host, kProblemHoldStill);
    }
  }

  // Timed pace needs no bias; gyro pace needs a still bar and a sane gravity.
  bool readyToLatch() const { return plan_.pace != Pace::Gyro || motion_.readyForBias(); }

  // Bias and top end, then READY on Go: wait for a sweep, or the timed clock.
  void latchAndGo(Host &host) {
    sensedTopAtHighX_ = motion_.topAtHighX(host.orientation(), imuAxisFlip_, sensedTopAtHighX_);
    slit_.configure(settings_.slitPx(), sensedTopAtHighX_ != settings_.flip);  // lb_flip swaps it
    sound::cue(core::Cue::Go);
    if (plan_.pace == Pace::Timed) {
      tracker_.beginTimed(sweepParams(), kTimedMs, micros());
    } else {
      tracker_.beginGyro(sweepParams(), motion_.bias(), motion_.gravityUnit(), micros());
    }
    slit_.resetPacing();
    orderSet_ = false;
    phase_ = Phase::Ready;
  }

  SweepParams sweepParams() const {
    SweepParams params;
    params.columns = strip_.columns;
    params.sweepDeg = sweepDegFor(strip_.columns, settings_.wide);
    params.latencyMs = settings_.latencyMs();
    params.requiredDirection = requiredDirection_;  // 0 on the first pass
    return params;
  }

  void updateSweep(Host &host, uint32_t now) {
    const uint32_t nowUs = micros();
    tracker_.tick(nowUs);
    if (tracker_.finished()) {
      finishPass(host, now);
      return;
    }
    if (!orderSet_ && tracker_.painting()) {
      // Once per pass: the photo reads left to right whichever way it went.
      reversed_ = columnsReversed(tracker_.direction(), settings_.mirror);
      orderSet_ = true;
    }
    slit_.paint(host.display(), strip_, tracker_, reversed_, nowUs);
  }

  void finishPass(Host &host, uint32_t now) {
    slit_.solid(host.display(), kBlack);
    const SweepState state = tracker_.state();
    if (state == SweepState::FalseStart) {
      // A twitch: no cue, wait again; the arm timeout still counts from READY.
      tracker_.restartWaiting();
      slit_.resetPacing();
      orderSet_ = false;
      return;
    }
    if (state == SweepState::TimedOut) {
      Serial.println("[lab-brush] no sweep before the arm timeout");
      if (passes_ == 0) {
        failArmed(host, kProblemNoSweep);
      } else {
        sound::cue(core::Cue::Done);  // the result line keeps the last take
        leaveArmed(host);
      }
      return;
    }
    const SweepStats stats = tracker_.stats();
    sound::cue(cueFor(recordTake(setup_, state, stats)));
    ++passes_;
    if (!stats.timed && stats.direction != 0) {
      requiredDirection_ = stats.direction;  // repeat takes go the same way
    }
    logTake(setup_, settings_.latencyMs(), slit_.maxFlushUs(), MotionSensor::instance().measuredRateHz());
    if (stats.timed && passes_ >= kTimedMaxPasses) {
      leaveArmed(host);
      return;
    }
    phase_ = Phase::Rearm;
    rearmStartMs_ = now;
    motion_.restartStillness(kRearmStillMs);
  }

  // Timed: a short wait, then a fresh countdown (the clock needs a warning).
  // Gyro: once held still again, a new bias and straight back to READY.
  void updateRearm(Host &host, uint32_t now) {
    const uint32_t waited = now - rearmStartMs_;
    if (plan_.pace != Pace::Gyro) {
      if (waited >= kRearmStillMs) {
        startCountdown(now);
      }
    } else if (readyToLatch()) {
      latchAndGo(host);
    } else if (waited >= kArmTimeoutMs) {
      motion_.logStillness("not still for a repeat take");
      failArmed(host, kProblemNotRested);
    }
  }

  Settings settings_;
  SetupView setup_;  // the setup screen's lines: last take, problem, note
  ListMenu menu_;
  core::TouchTracker touch_;
  core::TapGuard tapGuard_;
  Phase phase_ = Phase::Setup;
  bool imuOk_ = false;
  bool imuAxisFlip_ = false;  // pref lab_xflip, from Motion check
  Strip strip_;
  PacePlan plan_;  // fixed at arm
  BrushMotion motion_;
  SweepTracker tracker_;
  SlitPainter slit_;
  Countdown countdown_;
  uint8_t passes_ = 0;  // this arm
  int requiredDirection_ = 0;
  bool sensedTopAtHighX_ = false;  // last known top end, before lb_flip
  bool orderSet_ = false;
  bool reversed_ = false;
  uint32_t rearmStartMs_ = 0;
  uint32_t lastUpdateMs_ = 0;
};

}  // namespace

Mode &lightBrushMode() {
  static LightBrushMode mode;
  return mode;
}

}  // namespace lab
