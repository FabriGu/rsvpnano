// Lab > Bar Crawl: a tilt-driven one-line dungeon with a daily corridor.
//
// The whole 640 px bar is the dungeon and the joystick. Rules, generator, par,
// run planning and lane drawing are Arduino-free in core/ (host-tested in
// test/test_lab_barcrawl). This file is the control side: lifecycle, sensor ->
// Inputs, touch and buttons, the run, the daily commit, sound.
// BarCrawlScreens.cpp says what each screen shows; BarCrawlView draws it;
// BarCrawlPrefs stores it. Tuning: core/BarCrawlTuning.h, docs/lab/bar-crawl.md.
//
// Controls: tilt runs; any contact landing on the glass pokes (TouchStart, on
// purpose: a stray contact costs only the 250 ms cooldown, and a release-only
// poke was invisible under a resting thumb); tilting the right end down for
// 500 ms starts a run, so the glass is never needed to begin. During a run BOOT
// pauses and PWR is swallowed; everywhere else the buttons keep their Lab
// meaning. A run nobody is playing pauses itself (IdleWatch).
#include "lab/barcrawl/BarCrawlMode.h"

#include <cmath>

#include "lab/LabModes.h"
#include "lab/barcrawl/BarCrawlPrefs.h"
#include "lab/barcrawl/BarCrawlText.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"

namespace lab {

namespace barcrawl {

namespace {

using namespace text;
using core::Cue;

constexpr uint32_t kKeepAwakeAfterInputMs = 30000;
constexpr uint32_t kPenaltyShowMs = 1500;  // "+3" in the header after a death
// The kill chirp: the palette has no "something died" cue.
constexpr uint16_t kKillHz1 = 900;
constexpr uint16_t kKillHz2 = 1400;
constexpr uint16_t kKillNoteMs = 45;

String sensitivityRow(Sensitivity sensitivity) {
  static const char *const kNames[3] = {"Low", "Med", "High"};
  return String("Sensitivity: ") + kNames[static_cast<uint8_t>(sensitivity)];
}

int32_t today() { return clock::valid() ? clock::localDayNumber() : kNoDay; }

}  // namespace

// Awake for the whole run (nobody touches the screen while tilting), and for
// 30 s after the last touch or button elsewhere.
bool BarCrawlMode::keepAwake() const {
  return screen_ == Screen::Run ||
         static_cast<int32_t>(lastNowMs_ - lastInputMs_) < static_cast<int32_t>(kKeepAwakeAfterInputMs);
}

void BarCrawlMode::enter(Host &host, uint32_t nowMs) {
  imuOk_ = MotionSensor::instance().begin();
  flip_ = host.prefs().getBool(kPrefAxisFlip, false);
  const StoredState stored = loadPrefs(host.prefs());
  sensitivity_ = stored.sensitivity;
  daily_ = stored.daily;
  runs_ = stored.runs;
  soundOk_ = sound::begin();
  if (!soundOk_) {
    Serial.println("[lab-barcrawl] speaker unavailable: visual cues only");
  }
  if (!imuOk_) {
    Serial.println("[lab-barcrawl] no motion sensor: mode cannot run");
  }
  tiltFilter_.reset();
  tiltG_ = 0.0f;
  haveSample_ = false;
  lastSampleMs_ = millis();  // begin() above may have blocked
  pokePending_ = false;
  note_ = nullptr;
  tracker_.cancel();
  game_.stop();
  lastNowMs_ = lastInputMs_ = penaltyUntilMs_ = nowMs;
  refreshDay();
  setScreen(imuOk_ ? Screen::Title : Screen::NoImu, nowMs);
}

// Idempotent. A live daily was committed when it started, so dropping the run
// leaves it DNF: nothing else needs saving.
void BarCrawlMode::exit(Host &) {
  sound::end();
  game_.stop();
  tracker_.cancel();
  if (screen_ != Screen::NoImu) {
    screen_ = Screen::Title;
  }
}

void BarCrawlMode::update(Host &host, uint32_t nowMs) {
  lastNowMs_ = nowMs;
  sound::tick(nowMs);
  pollMotion(host, nowMs);
  if (screen_ == Screen::Title || screen_ == Screen::Result) {
    updateWaiting(host, nowMs);
  } else if (screen_ == Screen::Run) {
    updateRun(host, nowMs);
  } else if (screen_ == Screen::Paused && nowMs - lastFrameMs_ >= kFrameMs) {
    lastFrameMs_ = nowMs;
    render(host, false);  // the footer band only, when a note expires
  }
}

void BarCrawlMode::onTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
  lastInputMs_ = nowMs;
  idle_.noteInput(nowMs);
  const Input::Gesture gesture = event.gesture;
  const bool isRelease = Input::isTouchReleaseGesture(gesture);
  core::TouchGesture released;
  if (gesture == Input::Gesture::TouchStart) {
    tracker_.start(event.x, event.y, nowMs);
  } else if (gesture == Input::Gesture::TouchMove) {
    tracker_.move(event.x, event.y);
  } else if (isRelease) {
    released = tracker_.release(event.x, event.y, nowMs);
  }
  if (screen_ == Screen::Options) {
    onOptionsTouch(host, event, released, nowMs);
    return;
  }
  if (screen_ == Screen::Run) {
    // Poke the moment a contact lands (Input::Gesture::TouchStart): the
    // documented exception to tap-on-release. Releases and swipes do nothing.
    pokePending_ = pokePending_ || gesture == Input::Gesture::TouchStart;
    return;
  }
  // Input's Tapped, or a quick release it called TouchEnd (moved past its
  // tolerance but inside the tap slop). Not every isTap: a resting thumb
  // lifting would tick.
  const bool tapped = gesture == Input::Gesture::Tapped ||
                      (gesture == Input::Gesture::TouchEnd && core::isDeliberateTap(released));
  if (screen_ == Screen::NoImu) {
    if (tapped) {
      host.requestExit();
    }
    return;
  }
  if (!isRelease || !tapGuard_.accepts(nowMs)) {
    return;
  }
  if (screen_ == Screen::Paused) {
    if (tapped) {
      resumeRun(host, nowMs);
    }
  } else if (tapped) {
    // Title and Result: nothing to tap; say how to start instead.
    sound::clear();
    sound::cue(Cue::Tick);
    showNote(kNoteNoTap, false, ui::kNoteMs, nowMs);
  } else if (screen_ == Screen::Title &&
             (gesture == Input::Gesture::TopEdgeSwiped ||
              gesture == Input::Gesture::BottomEdgeSwiped || released.isVSwipe)) {
    // Edge swipes too: on a 172 px screen most swipes start near an edge.
    menu_.setItems({sensitivityRow(sensitivity_), String("Back")}, 0);
    showScreen(host, Screen::Options, nowMs);
  }
}

// Consumes buttons only while a live run would otherwise be lost (BOOT pauses,
// PWR does nothing), and BOOT in Options (back to the title).
bool BarCrawlMode::onButton(Host &host, const Input::Event &event, uint32_t nowMs) {
  lastInputMs_ = nowMs;
  idle_.noteInput(nowMs);
  if (event.gesture != Input::Gesture::ShortPressed) {
    return false;
  }
  const bool boot = Input::hasControl(event.controls, Input::InputPrimary);
  if (screen_ == Screen::Run) {
    if (boot) {
      pauseRun(host, nullptr, nowMs);
      return true;
    }
    return Input::hasControl(event.controls, Input::InputPower);
  }
  if (screen_ == Screen::Options && boot) {
    showScreen(host, Screen::Title, nowMs);
    return true;
  }
  return false;
}

// The one place the screen changes, so TapGuard::screenChanged runs on every
// change and the start gate is re-armed (level first) on Title and Result.
void BarCrawlMode::setScreen(Screen screen, uint32_t nowMs) {
  screen_ = screen;
  tapGuard_.screenChanged(nowMs);
  if (screen == Screen::Title || screen == Screen::Result) {
    gate_.reset();
  }
}

void BarCrawlMode::showScreen(Host &host, Screen screen, uint32_t nowMs) {
  setScreen(screen, nowMs);
  render(host, true);
}

void BarCrawlMode::showNote(const char *note, bool problem, uint32_t ms, uint32_t nowMs) {
  note_ = note;
  noteProblem_ = problem;
  noteUntilMs_ = nowMs + ms;
}

void BarCrawlMode::pollMotion(Host &host, uint32_t nowMs) {
  MotionSample sample;
  if (!imuOk_ || !MotionSensor::instance().poll(nowMs, sample)) {
    return;
  }
  const float dtMs = haveSample_ ? static_cast<float>(sample.tMs - lastSampleMs_) : 0.0f;
  lastSampleMs_ = sample.tMs;
  haveSample_ = true;
  tiltG_ = tiltFilter_.update(longAxisG(sample, host.orientation(), flip_), dtMs, kTiltTauMs);
}

// No new sample for kSampleStaleMs: the sensor stopped answering. Sample times
// are millis() taken after nowMs, hence the signed difference.
bool BarCrawlMode::motionStale(uint32_t nowMs) const {
  return static_cast<int32_t>(nowMs - lastSampleMs_) > static_cast<int32_t>(kSampleStaleMs);
}

// --- Title, Options, Result -------------------------------------------------------

uint32_t BarCrawlMode::par(ParCache &cache, uint32_t seed, Twist twist) {
  const uint32_t startMs = millis();
  bool computed = false;
  const uint32_t ms = cache.get(seed, twist, &computed);
  if (computed) {
    Serial.printf("[lab-barcrawl] par %lu ms for seed %lu %s, computed in %lu ms\n",
                  static_cast<unsigned long>(ms), static_cast<unsigned long>(seed),
                  twistName(twist), static_cast<unsigned long>(millis() - startMs));
  }
  return ms;
}

// Today and its par: on enter, at midnight and when the clock is set.
void BarCrawlMode::refreshDay() {
  titleDay_ = today();
  if (titleDay_ != kNoDay) {
    dayPar_ = par(dayParCache_, dailySeed(titleDay_), twistForDay(titleDay_));
  }
}

// Title and Result: the start gate, then a frame of the ruler and footer.
void BarCrawlMode::updateWaiting(Host &host, uint32_t nowMs) {
  if (gate_.update(motionStale(nowMs) ? NAN : tiltG_, sensitivity_, nowMs)) {
    startRun(host, nowMs);
    return;
  }
  if (screen_ == Screen::Title && today() != titleDay_) {
    refreshDay();  // midnight, or the clock was just set
    render(host, true);
    return;
  }
  if (nowMs - lastFrameMs_ >= kFrameMs) {
    lastFrameMs_ = nowMs;
    render(host, false);
  }
}

void BarCrawlMode::onOptionsTouch(Host &host, const Input::Event &event,
                                  const core::TouchGesture &released, uint32_t nowMs) {
  const ListMenu::Action action = menu_.onTouch(event, nowMs);
  if (action == ListMenu::Action::Moved) {
    sound::clear();
    sound::cue(Cue::Tick);  // a menu move ticks, as in every Lab list
    render(host, true);
    return;
  }
  if (action != ListMenu::Action::Selected || !tapGuard_.accepts(nowMs)) {
    return;
  }
  if (menu_.selected() != 0) {
    showScreen(host, Screen::Title, nowMs);  // Back
    return;
  }
  if (!core::isDeliberateTap(released)) {
    // A resting thumb lifting must not change a stored setting; the touch is
    // still acknowledged so the screen does not look frozen.
    sound::clear();
    sound::cue(Cue::Tick);
    return;
  }
  const Sensitivity before = sensitivity_;
  sensitivity_ = static_cast<Sensitivity>((static_cast<uint8_t>(sensitivity_) + 1) % 3);
  if (!saveSensitivity(host.prefs(), sensitivity_)) {
    sensitivity_ = before;
    showNote(kNoteSensNotSaved, true, ui::kProblemNoteMs, nowMs);
    showScreen(host, Screen::Title, nowMs);
    return;
  }
  sound::clear();
  sound::cue(Cue::Confirm);
  menu_.setItem(0, sensitivityRow(sensitivity_));
  render(host, true);
}

// --- Run --------------------------------------------------------------------------

void BarCrawlMode::startRun(Host &host, uint32_t nowMs) {
  runDay_ = today();
  note_ = nullptr;
  plan_ = planRun(daily_, runs_, runDay_, micros());
  runPar_ = par(plan_.onDailySeed ? dayParCache_ : practiceParCache_, plan_.seed, plan_.twist);
  if (plan_.scored) {
    // Committed now, before the first frame: quitting leaves it DNF.
    startDailyRun(daily_, runDay_);
    if (!saveDaily(host.prefs(), daily_)) {
      showNote(kNoteRunNotSaved, true, ui::kProblemNoteMs, nowMs);
    }
  }
  ghost_ = plan_.onDailySeed ? sessionGhost_.raceFor(plan_.seed) : nullptr;
  ghostNow_.clear();
  for (bool &died : died_) {
    died = false;
  }
  game_.startRun(plan_.seed, sensitivity_, plan_.twist);
  pokePending_ = false;
  penaltyUntilMs_ = nowMs;
  sound::cue(Cue::Go);
  Serial.printf("[lab-barcrawl] run start seed %lu %s par %lu %s\n",
                static_cast<unsigned long>(plan_.seed), twistName(plan_.twist),
                static_cast<unsigned long>(runPar_), plan_.scored ? "daily" : "practice");
  showScreen(host, Screen::Run, nowMs);
  restartClock();
}

// The run clock starts after the blocking work before it (par, the NVS
// commit, the full repaint), so none of it lands in the first frame's dtMs,
// where more than kAutoPauseGapMs would read as a stall.
void BarCrawlMode::restartClock() {
  const uint32_t t = millis();
  lastUpdateMs_ = lastFrameMs_ = t;
  idle_.reset(tiltG_, t);
}

void BarCrawlMode::updateRun(Host &host, uint32_t nowMs) {
  if (static_cast<int32_t>(nowMs - lastUpdateMs_) < 0) {
    // restartClock() ran after this loop took nowMs (a resume tap is handled
    // before update with the same nowMs): nothing to advance yet, and an
    // unsigned dtMs would wrap into a "stall".
    return;
  }
  const uint32_t dtMs = nowMs - lastUpdateMs_;
  lastUpdateMs_ = nowMs;
  // After a stall the samples are old too; that case is the auto-pause below.
  if (dtMs <= kAutoPauseGapMs && motionStale(nowMs)) {
    Serial.println("[lab-barcrawl] motion samples stopped: pausing");
    pauseRun(host, kReasonSensor, nowMs);
    return;
  }
  Inputs inputs;
  inputs.tiltG = tiltG_;
  inputs.poke = pokePending_;
  pokePending_ = false;
  const Events events = game_.advance(dtMs, inputs);
  onEvents(events, nowMs);
  if (events.has(Events::AutoPaused)) {
    pauseRun(host, kReasonStall, nowMs);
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
  const IdleVerdict verdict = idle_.update(tiltG_, nowMs);
  if (verdict != IdleVerdict::Playing) {
    Serial.println("[lab-barcrawl] nobody is playing: pausing");
    pauseRun(host, verdict == IdleVerdict::Still ? kReasonStill : kReasonNoProgress, nowMs);
    return;
  }
  if (nowMs - lastFrameMs_ >= kFrameMs) {
    lastFrameMs_ = nowMs;
    drawRunFrame(host.display(), nowMs, false);
  }
}

// One cue per event; every one has a visual twin in the lane or header.
void BarCrawlMode::onEvents(const Events &events, uint32_t nowMs) {
  if (events.has(Events::Death)) {
    penaltyUntilMs_ = nowMs + kPenaltyShowMs;
    sound::cue(Cue::Error);
    return;
  }
  if (events.has(Events::Poke)) {
    sound::clear();
    sound::cue(Cue::Tick);
  }
  if (events.has(Events::Kill)) {
    sound::note(kKillHz1, kKillNoteMs);
    sound::note(kKillHz2, kKillNoteMs);
  }
  if (events.has(Events::Clear)) {
    died_[game_.corridorIndex() % kMaxCorridors] = game_.corridorDeaths() > 0;
    sound::cue(Cue::SuccessShort);
  }
}

void BarCrawlMode::pauseRun(Host &host, const char *reason, uint32_t nowMs) {
  game_.setPaused(true);
  pauseReason_ = reason;
  showScreen(host, Screen::Paused, nowMs);
}

void BarCrawlMode::resumeRun(Host &host, uint32_t nowMs) {
  if (motionStale(nowMs)) {
    // A no-op tap still answers: Tick, and why it cannot resume.
    pauseReason_ = kReasonSensor;
    sound::clear();
    sound::cue(Cue::Tick);
    showNote(kNoteCannotResume, true, ui::kProblemNoteMs, nowMs);
    render(host, true);
    return;
  }
  game_.setPaused(false);
  pokePending_ = false;
  pauseReason_ = nullptr;
  showScreen(host, Screen::Run, nowMs);
  restartClock();
}

void BarCrawlMode::finishRun(Host &host, uint32_t nowMs) {
  result_ = ResultInfo{};
  result_.runMs = game_.totalMs();
  result_.parMs = runPar_;
  result_.day = runDay_;
  result_.daily = plan_.scored;
  const char *failNote = nullptr;
  if (plan_.scored) {
    const DailyOutcome outcome = finishDailyRun(daily_, runDay_, result_.runMs, runPar_);
    result_.scored = outcome.scored;
    result_.newBest = outcome.newBest;
    if (outcome.scored && !saveDaily(host.prefs(), daily_)) {
      failNote = kNoteDailyNotSaved;
    }
  }
  result_.streak = daily_.streak;
  runs_ = runs_ < UINT16_MAX ? static_cast<uint16_t>(runs_ + 1) : runs_;
  if (!saveRuns(host.prefs(), runs_) && failNote == nullptr) {
    failNote = kNoteRunNotSaved;
  }
  if (plan_.onDailySeed) {
    result_.haveSessionBest = true;
    result_.sessionBestMs = sessionGhost_.offer(plan_.seed, result_.runMs, ghostNow_);
  }
  // One mark per corridor: the spoiler-free share line next to the date.
  const uint8_t corridors =
      game_.corridorsInRun() < kMaxCorridors ? game_.corridorsInRun() : kMaxCorridors;
  for (uint8_t i = 0; i < corridors; ++i) {
    marks_[i] = died_[i] ? 'X' : '#';
  }
  marks_[corridors] = '\0';
  Serial.printf("[lab-barcrawl] run done %lu ms (par %lu), %u deaths, %s%s\n",
                static_cast<unsigned long>(result_.runMs), static_cast<unsigned long>(runPar_),
                static_cast<unsigned>(game_.deaths()), marks_, result_.scored ? ", scored" : "");
  game_.stop();
  if (failNote != nullptr) {
    showNote(failNote, true, ui::kProblemNoteMs, nowMs);
  }
  sound::cue(result_.newBest ? Cue::Success : Cue::Done);
  showScreen(host, Screen::Result, nowMs);
}

}  // namespace barcrawl

Mode &barCrawlMode() {
  static barcrawl::BarCrawlMode mode;
  return mode;
}

}  // namespace lab
