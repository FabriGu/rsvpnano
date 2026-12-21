// Lab > Rainstick: tilt the bar and 2,400 grains pour along it through a field
// of pegs; every peg hit is synthesised live on the speaker. A finger held
// still is a dam, a tap plucks a peg, a shake scatters the sand, a vertical
// swipe opens Sound and Timer. With the timer on, a neck at mid-bar lets one
// grain through at a time: stand the bar on end and it runs 5, 10 or 25 min.
//
// This file owns the screens (tube, options, fatal), the settings and the
// audio; Tube.cpp is the tube itself. The sand, picture, sound and timer
// (core/) are Arduino-free and tested in test/test_lab_rainstick; every knob is
// in core/RainstickTuning.h. Controls and the first-flash checklist:
// docs/lab/rainstick.md.
#include <cmath>

#include <esp_heap_caps.h>

#include "display/DisplayManager.h"
#include "lab/LabModes.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/AudioEngine.h"
#include "lab/hal/MotionSensor.h"
#include "lab/rainstick/RainstickOptions.h"
#include "lab/rainstick/Tube.h"
#include "lab/rainstick/core/NoteRun.h"
#include "lab/rainstick/core/RainSynth.h"
#include "lab/rainstick/core/RainstickTuning.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"

namespace lab {

namespace {

using namespace rainstick;

constexpr const char *kPrefMaterial = "rs_mat";  // uchar 0..2: index into kMaterials
constexpr const char *kPrefTimer = "rs_timer";   // uchar 0..3: index into kTimerDurationsMs
constexpr char kNothingToPour[] = "NOTHING TO POUR WITH";
constexpr char kSandNeedsRam[] = "THE SAND NEEDS 42 KB OF RAM";
constexpr char kNotSaved[] = " NOT SAVED";
const String kNoProblem;  // passed by reference, so the hot loop copies no String
static_assert(core::tinyTextOk(kNothingToPour) && core::tinyTextOk(kSandNeedsRam) && core::tinyTextOk(kNotSaved),
              "tiny font");

// Milliseconds from thenMs to nowMs, 0 when thenMs is the later one (the App
// hands every call in one loop pass the same nowMs, so millis() can be ahead).
uint32_t since(uint32_t nowMs, uint32_t thenMs) {
  const int32_t elapsed = static_cast<int32_t>(nowMs - thenMs);
  return elapsed > 0 ? static_cast<uint32_t>(elapsed) : 0;
}

class RainstickMode final : public Mode {
 public:
  const char *id() const override { return "rainstick"; }
  const char *label() const override { return "Rainstick"; }

  // Awake while the timer runs on the tube (in the options list it is frozen,
  // so it does not count); otherwise for kKeepAwakeMs after the last touch or
  // a change of the smoothed tilt. Moving sand and a constant sensor offset
  // never count, so a bar lying on a table still goes to standby.
  bool keepAwake() const override {
    return (screen_ == Screen::Tube && tube_.timerRunning()) ||
           ((screen_ == Screen::Tube || screen_ == Screen::Options) && session_.awake);
  }

  void enter(Host &host, uint32_t nowMs) override {
    exit(host);  // never leak a previous session's buffers or audio task
    session_.lastActivityMs = nowMs;
    guard_.screenChanged(nowMs);
    if (!MotionSensor::instance().begin()) {
      Serial.println("[rainstick] IMU unavailable; nothing to pour with");
      return fatal(ui::kNoMotionSensor, kNothingToPour);
    }
    // Internal RAM: the grid is read once per column per frame and written by
    // every grain every step, too hot for PSRAM.
    grid_ = static_cast<uint8_t *>(heap_caps_malloc(SandSim::kGridBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    grains_ = static_cast<Grain *>(heap_caps_malloc(SandSim::kGrainBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (grid_ == nullptr || grains_ == nullptr) {
      Serial.printf("[rainstick] out of memory: need %u + %u bytes, largest free block %u\n",
                    static_cast<unsigned>(SandSim::kGridBytes), static_cast<unsigned>(SandSim::kGrainBytes),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
      freeBuffers();
      return fatal(ui::kOutOfMemory, kSandNeedsRam);
    }
    const uint32_t seed = micros() | 1u;
    material_ = host.prefs().getUChar(kPrefMaterial, 0) % kMaterialCount;
    timerIndex_ = host.prefs().getUChar(kPrefTimer, 0) % kTimerSettings;
    synth_.reset(seed);
    synth_.setMaterial(material_);
    // No codec, or the task could not start: the mode runs silent and says so.
    audioOk_ = audio::start(&RainSynth::renderThunk, &synth_);
    tube_.begin(grid_, grains_, seed, timerIndex_, material_, audioOk_ ? &synth_ : nullptr,
                host.prefs().getBool(kPrefAxisFlip, false), nowMs);
    screen_ = Screen::Tube;
    if (!audioOk_) {
      Serial.println("[rainstick] no sound: audio did not start (see [lab-audio])");
      problem(String(ui::kNoSpeaker) + kWatchTheSand, nowMs);
    }
  }

  // The single cleanup; safe to call twice and from any state.
  void exit(Host &) override {
    audio::stop();  // first: the task must not be mid-render when state goes away
    audioOk_ = false;
    tube_.end();
    freeBuffers();
    session_ = Session{};
    screen_ = Screen::Closed;
  }

  void update(Host &host, uint32_t nowMs) override {
    if (screen_ != Screen::Tube && screen_ != Screen::Options) {
      return;
    }
    audio::heartbeat(nowMs);
    for (Impact note; session_.notes.next(nowMs, note);) {
      push(note);
    }
    updateKeepAwake(nowMs);
    if (screen_ == Screen::Options) {
      if (!session_.problem.isEmpty() && !problemActive(nowMs)) {
        session_.problem = String();
        renderOptions(host.display(), nowMs);
      }
      return;  // the sand waits while the list is open
    }
    if (tube_.update(host, nowMs, problemActive(nowMs) ? session_.problem : kNoProblem)) {
      session_.notes.start(kDoneRun, nowMs);  // TIME UP
    }
  }

  void render(Host &host, bool full) override {
    DisplayManager &display = host.display();
    if (screen_ == Screen::Fatal) {
      ui::notice(display, fatalHead_, fatalDetail_, ui::kBackToLab, true);
      display.canvasFlush();
    } else if (screen_ == Screen::Options) {
      renderOptions(display, millis());
    } else if (screen_ == Screen::Tube) {
      tube_.render(display, full);
    }
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    session_.lastActivityMs = nowMs;
    if (screen_ == Screen::Options) {
      return onOptionsTouch(host, event, nowMs);
    }
    if (screen_ == Screen::Fatal) {
      // Any tap leaves; there is no auto-exit.
      if (event.gesture == Input::Gesture::Tapped && guard_.accepts(nowMs)) {
        host.requestExit();
      }
      return;
    }
    if (screen_ != Screen::Tube) {
      return;
    }
    const Tube::Gesture gesture = tube_.onTouch(event, nowMs);
    if (gesture == Tube::Gesture::None || !guard_.accepts(nowMs)) {
      return;
    }
    if (gesture == Tube::Gesture::Swipe) {
      openOptions(host, nowMs);
    } else {
      tube_.pluck(event.x, event.y);  // no rest gate, nothing stored
    }
  }

  // BOOT in the options list goes back to the tube; everywhere else the Lab
  // defaults apply (BOOT: Lab list, PWR: main menu, BOOT hold: standby).
  bool onButton(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (screen_ == Screen::Options && event.gesture == Input::Gesture::ShortPressed &&
        Input::hasControl(event.controls, Input::InputPrimary)) {
      closeOptions(host, nowMs);
      return true;
    }
    return false;
  }

 private:
  enum class Screen : uint8_t { Closed, Tube, Options, Fatal };

  // Everything that belongs to one visit (the sand's own is in Tube), reset
  // with session_ = Session{}.
  struct Session {
    bool awake = true;
    uint8_t timerAtOpen = 0;
    float tiltRef = 0.0f;
    NoteSchedule notes;  // the TIME UP run and the material preview
    String problem;      // an accent note: NO SPEAKER on entry, <ROW> NOT SAVED
    uint32_t problemMs = 0;
    uint32_t lastActivityMs = 0;
  };

  void fatal(const char *headline, const char *detail) {
    fatalHead_ = headline;
    fatalDetail_ = detail;
    screen_ = Screen::Fatal;  // the framework calls render() next
  }

  void freeBuffers() {
    heap_caps_free(grid_);  // a null pointer is fine
    heap_caps_free(grains_);
    grid_ = nullptr;
    grains_ = nullptr;
  }

  void push(const Impact &impact) {
    if (audioOk_) {
      synth_.push(impact);
    }
  }

  void problem(const String &text, uint32_t nowMs) {
    session_.problem = text;
    session_.problemMs = nowMs;
  }

  bool problemActive(uint32_t nowMs) const {
    return !session_.problem.isEmpty() && since(nowMs, session_.problemMs) < ui::kProblemNoteMs;
  }

  void updateKeepAwake(uint32_t nowMs) {
    const float tilt = tube_.gravity();
    if (std::fabs(tilt - session_.tiltRef) > kKeepAwakeTiltDeltaG) {
      session_.tiltRef = tilt;
      session_.lastActivityMs = nowMs;
    }
    session_.awake = since(nowMs, session_.lastActivityMs) < kKeepAwakeMs;
  }

  // --- Options list: Sound, Timer, Back ----------------------------------------
  void openOptions(Host &host, uint32_t nowMs) {
    screen_ = Screen::Options;
    session_.timerAtOpen = timerIndex_;
    options_.open(material_, timerIndex_, nowMs);
    guard_.screenChanged(nowMs);
    renderOptions(host.display(), nowMs);
  }

  void closeOptions(Host &host, uint32_t nowMs) {
    if (timerIndex_ != session_.timerAtOpen) {
      tube_.setTimer(timerIndex_);  // a fresh pile, with the neck when the timer is on
    }
    screen_ = Screen::Tube;
    guard_.screenChanged(nowMs);
    tube_.resume(nowMs);
    render(host, true);
  }

  void renderOptions(DisplayManager &display, uint32_t nowMs) {
    String note;
    if (problemActive(nowMs)) {
      note = session_.problem;
    } else if (!audioOk_) {
      note = String(ui::kNoSpeaker) + kWatchTheSand;
    }
    options_.render(display, note);
  }

  void onOptionsTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
    switch (options_.onTouch(event, nowMs)) {
      case RainstickOptions::Action::None:
        return;
      case RainstickOptions::Action::Moved:
        push(kMenuTick);
        break;
      case RainstickOptions::Action::Sound:
        material_ = static_cast<uint8_t>((material_ + 1) % kMaterialCount);
        synth_.setMaterial(material_);
        tube_.setMaterial(material_);
        save(host, kPrefMaterial, material_, "SOUND", nowMs);
        session_.notes.start(kPreviewRun, nowMs);  // four notes in the new voice
        break;
      case RainstickOptions::Action::Timer:
        timerIndex_ = static_cast<uint8_t>((timerIndex_ + 1) % kTimerSettings);
        save(host, kPrefTimer, timerIndex_, "TIMER", nowMs);
        push(kTimerTick);
        break;
      case RainstickOptions::Action::Back:
        return closeOptions(host, nowMs);
    }
    options_.setValues(material_, timerIndex_);
    renderOptions(host.display(), nowMs);
  }

  void save(Host &host, const char *key, uint8_t value, const char *row, uint32_t nowMs) {
    if (host.prefs().putUChar(key, value) == 0) {
      Serial.printf("[rainstick] could not save %s\n", key);
      problem(String(row) + kNotSaved, nowMs);
    }
  }

  Screen screen_ = Screen::Closed;
  Session session_;
  const char *fatalHead_ = "";
  const char *fatalDetail_ = "";
  uint8_t *grid_ = nullptr;
  Grain *grains_ = nullptr;
  Tube tube_;
  RainSynth synth_;  // lives as long as the mode object: an audio task that is slow to stop still has it
  core::TapGuard guard_;
  RainstickOptions options_;
  uint8_t material_ = 0;
  uint8_t timerIndex_ = 0;
  bool audioOk_ = false;
};

}  // namespace

Mode &rainstickMode() {
  static RainstickMode mode;
  return mode;
}

}  // namespace lab
