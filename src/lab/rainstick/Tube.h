#pragma once

#include <Arduino.h>

#include "input/Input.h"
#include "lab/LabMode.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"
#include "lab/rainstick/TubeOverlay.h"
#include "lab/rainstick/core/RainSynth.h"
#include "lab/rainstick/core/SandSim.h"
#include "lab/rainstick/core/SandTimer.h"

// The Rainstick tube: the immersive screen. Motion pours the sand, a touch is
// a dam, a pluck or a swipe, the timer meters grains through the neck, and
// every frame goes straight from the grid to the panel with the footer text
// boxes on top. RainstickMode owns the screens, settings and audio; this owns
// one visit's sand.
namespace lab::rainstick {

class Tube {
 public:
  enum class Gesture : uint8_t { None, Swipe, Tap };

  // A visit on the lent buffers. synth nullptr: silent (impacts are dropped).
  void begin(uint8_t *grid, Grain *grains, uint32_t seed, uint8_t timerIndex, uint8_t material, RainSynth *synth,
             bool flip, uint32_t nowMs);
  void end();  // detaches the buffers; safe to call twice

  // A fresh pile, with the neck when the timer is on.
  void setTimer(uint8_t timerIndex);
  void setMaterial(uint8_t material) { material_ = material; }
  // Back from the options list: no catch-up for the time away, full repaint due.
  void resume(uint32_t nowMs);

  // One loop pass: motion, dam, sand, timer, and a frame when one is due.
  // problem: an accent footer note while not empty. True on the pass the timer
  // finished.
  bool update(Host &host, uint32_t nowMs, const String &problem);
  // Raw touch events. A held-still touch is the dam (handled here); a release
  // that was not a dam is reported for the mode to act on.
  Gesture onTouch(const Input::Event &event, uint32_t nowMs);
  // A tap plucks the peg under the finger: one note and a glow.
  void pluck(int x, int y);
  // full: the canvas was painted by something else; draw the text again.
  void render(DisplayManager &display, bool full);

  bool timerRunning() const { return timer_.state() == TimerState::Running; }
  float gravity() const { return sim_.gravity(); }

 private:
  // Everything that belongs to one visit, reset with session_ = Session{}.
  struct Session {
    bool dirty = true;
    bool damOn = false;
    bool touchMoved = false;  // moved past kDamStillPx before the dam armed
    bool imuStale = false;
    bool hintDone = false;
    bool flashFrame = false;  // one tinted frame: the visible answer to a shake or TIME UP
    bool doneNote = false;
    float inputG = 0.0f;
    uint32_t doneMs = 0;
    uint32_t enteredMs = 0;
    uint32_t lastSimMs = 0;
    uint32_t lastSampleMs = 0;
    uint32_t lastFrameMs = 0;
    uint32_t lastDiagnosticsMs = 0;
    uint32_t frameWorstMs = 0;
    uint32_t windowSteps = 0;
    uint32_t windowImpacts = 0;
  };

  void push(const Impact &impact);
  void pollMotion(Host &host, uint32_t nowMs);
  void updateDam(uint32_t nowMs);
  void runSimulation(uint32_t nowMs);
  void updateTimer(uint32_t nowMs);
  void composeOverlay(DisplayManager &display, uint32_t nowMs, const String &problem);
  void drawFrame(DisplayManager &display, uint32_t nowMs);
  void logDiagnostics(uint32_t nowMs);

  Session session_;
  SandSim sim_;
  StepClock clock_;
  SandTimer timer_;
  core::ShakeDetector shake_;
  core::TouchTracker tracker_;
  TubeOverlay overlay_;
  RainSynth *synth_ = nullptr;
  uint32_t seed_ = 1;
  uint8_t timerIndex_ = 0;
  uint8_t material_ = 0;
  bool flip_ = false;
};

}  // namespace lab::rainstick
