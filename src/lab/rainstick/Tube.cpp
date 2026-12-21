#include "lab/rainstick/Tube.h"

#include <cmath>
#include <cstdlib>

#include "display/DisplayManager.h"
#include "lab/hal/MotionSensor.h"
#include "lab/rainstick/core/RainstickTuning.h"

namespace lab::rainstick {

namespace {

constexpr uint32_t kDiagnosticsMs = 5000;

// Milliseconds from thenMs to nowMs, 0 when thenMs is the later one. The App
// hands every call in one loop pass the same nowMs, taken before a slow
// enter() or a screen flush, so a timestamp from millis() can be "ahead".
uint32_t since(uint32_t nowMs, uint32_t thenMs) {
  const int32_t elapsed = static_cast<int32_t>(nowMs - thenMs);
  return elapsed > 0 ? static_cast<uint32_t>(elapsed) : 0;
}

}  // namespace

void Tube::begin(uint8_t *grid, Grain *grains, uint32_t seed, uint8_t timerIndex, uint8_t material,
                 RainSynth *synth, bool flip, uint32_t nowMs) {
  session_ = Session{};
  session_.enteredMs = session_.lastSimMs = session_.lastSampleMs = session_.lastDiagnosticsMs = nowMs;
  session_.lastFrameMs = nowMs - kFrameIntervalMs;
  seed_ = seed;
  material_ = material;
  synth_ = synth;
  flip_ = flip;
  sim_.attach(grid, grains);
  setTimer(timerIndex);
  shake_.configure(kShake);
  shake_.reset();
  tracker_.cancel();
  overlay_.clear();
}

void Tube::end() {
  sim_.detach();
  synth_ = nullptr;
  tracker_.cancel();
  overlay_.clear();
  session_ = Session{};
}

void Tube::setTimer(uint8_t timerIndex) {
  timerIndex_ = timerIndex % kTimerSettings;
  sim_.reset(seed_, timerIndex_ != 0);
  clock_.reset();
  timer_.configure(kTimerDurationsMs[timerIndex_]);
  session_.dirty = true;
}

void Tube::resume(uint32_t nowMs) {
  session_.lastSimMs = session_.lastSampleMs = nowMs;
  session_.damOn = false;
  sim_.clearDam();
  tracker_.cancel();
  timer_.resume(nowMs);
  session_.dirty = true;
}

bool Tube::update(Host &host, uint32_t nowMs, const String &problem) {
  const bool wasDone = timer_.state() == TimerState::Done;
  pollMotion(host, nowMs);
  updateDam(nowMs);
  runSimulation(nowMs);
  if (since(nowMs, session_.lastFrameMs) >= kFrameIntervalMs) {
    composeOverlay(host.display(), nowMs, problem);
    if (session_.dirty) {
      drawFrame(host.display(), nowMs);
    } else {
      session_.lastFrameMs = nowMs;  // nothing to draw: look again in one frame interval, not every pass
    }
  }
  logDiagnostics(nowMs);
  return !wasDone && timer_.state() == TimerState::Done;
}

Tube::Gesture Tube::onTouch(const Input::Event &event, uint32_t nowMs) {
  if (event.gesture == Input::Gesture::TouchStart) {
    tracker_.start(event.x, event.y, nowMs);
    session_.touchMoved = false;
    return Gesture::None;
  }
  if (event.gesture == Input::Gesture::TouchMove) {
    tracker_.move(event.x, event.y);
    if (std::abs(tracker_.dx()) > kDamStillPx || std::abs(tracker_.dy()) > kDamStillPx) {
      session_.touchMoved = true;  // a swipe in progress never becomes a dam
    }
    return Gesture::None;
  }
  if (!Input::isTouchReleaseGesture(event.gesture) || !tracker_.active()) {
    return Gesture::None;
  }
  const core::TouchGesture gesture = tracker_.release(event.x, event.y, nowMs);
  if (session_.damOn) {
    session_.damOn = false;  // a touch that was a dam is never also a tap or a swipe
    sim_.clearDam();
    session_.dirty = true;
    return Gesture::None;
  }
  return gesture.isVSwipe ? Gesture::Swipe : (gesture.isTap ? Gesture::Tap : Gesture::None);
}

void Tube::pluck(int x, int y) {
  push(Impact{static_cast<uint16_t>(x / kCellPx), kPluckEnergy, ImpactKind::Peg});
  sim_.glowNearest(x / kCellPx, y / kCellPx);
  session_.dirty = true;
}

void Tube::render(DisplayManager &display, bool full) {
  if (full) {
    overlay_.redraw(display);
  }
  drawFrame(display, millis());
}

void Tube::push(const Impact &impact) {
  if (synth_ != nullptr) {
    synth_->push(impact);
  }
}

void Tube::pollMotion(Host &host, uint32_t nowMs) {
  MotionSample sample;
  if (MotionSensor::instance().poll(nowMs, sample)) {
    session_.lastSampleMs = sample.tMs;
    if (session_.imuStale) {
      session_.imuStale = false;
      Serial.println("[rainstick] IMU answering again");
    }
    // Long axis only: no short-axis sign is involved anywhere in this mode.
    session_.inputG = longAxisG(sample, host.orientation(), flip_);
    if (shake_.feed(sample.ax, sample.ay, sample.az, sample.tMs)) {
      sim_.scatter();
      if (synth_ != nullptr) {
        synth_->thunder();
      }
      session_.flashFrame = true;
      session_.dirty = true;
    }
    return;
  }
  if (!session_.imuStale && since(nowMs, session_.lastSampleMs) > kImuStaleMs) {
    // A healthy sensor delivers at least every MotionSensor::kDuplicateTimeoutMs
    // even when still. Do not keep pouring on a stale reading.
    session_.imuStale = true;
    session_.inputG = 0.0f;
    Serial.println("[rainstick] IMU stopped answering; sand paused (see [lab-imu])");
  }
}

// A touch held still for kDamArmMs becomes the dam; dragging then moves it.
void Tube::updateDam(uint32_t nowMs) {
  if (!tracker_.active() || (!session_.damOn && (session_.touchMoved || tracker_.heldMs(nowMs) < kDamArmMs))) {
    return;
  }
  session_.damOn = true;
  const int cellX = tracker_.x() / kCellPx;
  const int cellY = tracker_.y() / kCellPx;
  if (!sim_.damActive() || sim_.damX() != cellX || sim_.damY() != cellY) {
    sim_.setDam(cellX, cellY);
    session_.dirty = true;
  }
}

void Tube::runSimulation(uint32_t nowMs) {
  const uint32_t elapsedMs = since(nowMs, session_.lastSimMs);
  if (elapsedMs == 0) {
    return;
  }
  session_.lastSimMs = nowMs;
  const int steps = clock_.advance(elapsedMs);
  for (int step = 0; step < steps; ++step) {
    sim_.step(session_.inputG);
    if (synth_ != nullptr) {
      uint32_t unplayed = sim_.impactOverflow();
      for (int i = 0; i < sim_.impactCount(); ++i) {
        unplayed += synth_->push(sim_.impacts()[i]) ? 0 : 1;  // ring full: it joins the noise bed
      }
      synth_->addOverflow(unplayed);
    }
    session_.hintDone = session_.hintDone || sim_.movedLastStep() > 0;
    // Moved sand, or a lit peg, to draw.
    session_.dirty = session_.dirty || sim_.movedLastStep() > 0 || sim_.impactCount() > 0;
    session_.windowImpacts += static_cast<uint32_t>(sim_.impactCount()) + sim_.impactOverflow();
  }
  session_.windowSteps += static_cast<uint32_t>(steps);
  if (steps > 0 && timer_.state() != TimerState::Off) {
    updateTimer(nowMs);
  }
}

void Tube::updateTimer(uint32_t nowMs) {
  const SandTimer::Step step = timer_.update(sim_.gravity(), sim_.countBelowX(kNeckCol), nowMs);
  for (int i = 0; i < step.meters; ++i) {
    session_.dirty = sim_.meterNeck(step.meterDir) || session_.dirty;
  }
  if (timer_.state() == TimerState::Running) {
    session_.doneNote = false;
  }
  if (step.done) {
    session_.doneNote = true;
    session_.doneMs = nowMs;
    session_.flashFrame = true;
    session_.dirty = true;
  }
}

void Tube::composeOverlay(DisplayManager &display, uint32_t nowMs, const String &problem) {
  TubeStatus status;
  status.problem = problem;
  status.imuStale = session_.imuStale;
  status.timer = timer_.state();
  status.turnOver = timer_.tippedEmpty();
  status.timerMs = status.timer == TimerState::Idle ? timer_.durationMs() : timer_.remainingMs();
  status.timeUp = session_.doneNote && since(nowMs, session_.doneMs) < kDoneNoteMs;
  status.hint = !session_.hintDone && since(nowMs, session_.enteredMs) < kHintMs;
  status.noSpeaker = synth_ == nullptr;
  if (overlay_.show(display, tubeFooter(display, status))) {
    session_.dirty = true;
  }
}

void Tube::drawFrame(DisplayManager &display, uint32_t nowMs) {
  const bool flash = session_.flashFrame;
  session_.lastFrameMs = nowMs;
  const uint32_t frameMs = overlay_.flush(display, sim_, tubePalette(display, flash));
  session_.frameWorstMs = frameMs > session_.frameWorstMs ? frameMs : session_.frameWorstMs;
  // A struck peg fades over the next frames (CHIMES) or after one; a flash
  // frame owes one more to put the background back.
  session_.flashFrame = false;
  session_.dirty = sim_.decayGlow(kMaterials[material_ % kMaterialCount].glowDecayPerFrame) || flash;
}

void Tube::logDiagnostics(uint32_t nowMs) {
  if (since(nowMs, session_.lastDiagnosticsMs) < kDiagnosticsMs) {
    return;
  }
  session_.lastDiagnosticsMs = nowMs;
  Serial.printf("[rainstick] frame=%u ms steps=%u imu=%.0f Hz impacts=%u\n",
                static_cast<unsigned>(session_.frameWorstMs), static_cast<unsigned>(session_.windowSteps),
                MotionSensor::instance().measuredRateHz(), static_cast<unsigned>(session_.windowImpacts));
  session_.frameWorstMs = 0;
  session_.windowSteps = 0;
  session_.windowImpacts = 0;
}

}  // namespace lab::rainstick
