// Lab > Rainstick: tilt the bar and 2,400 grains pour along it through a field
// of pegs; every peg hit is synthesised live on the speaker. A finger on the
// glass is a dam, a shake scatters the sand with a rumble, a tap at rest
// changes the material.
//
// This file is the hardware glue only. The sand (core/SandSim), the picture
// (core/SandRaster) and the sound (core/RainSynth) are Arduino-free and tested
// on the host in test/test_lab_rainstick. Controls, constants and the
// first-flash checklist: docs/lab/rainstick.md.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

#include "display/DisplayManager.h"
#include "lab/LabModes.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/AudioEngine.h"
#include "lab/hal/MotionSensor.h"
#include "lab/rainstick/core/RainSynth.h"
#include "lab/rainstick/core/SandRaster.h"
#include "lab/rainstick/core/SandSim.h"

namespace lab {

namespace {

using rainstick::Grain;
using rainstick::RainSynth;
using rainstick::SandSim;

// --- Calibration (see docs/lab/rainstick.md) ---------------------------------
constexpr uint32_t kFrameIntervalMs = 33;       // at most 30 frames per second
constexpr uint32_t kOverlayMs = 1500;           // material name / hint on screen
constexpr uint32_t kErrorOverlayMs = 3000;      // "no sound" notice on entry
constexpr uint32_t kHintRestMs = 2000;          // rest before "TILT TO POUR" (shown once)
constexpr uint32_t kTapRestMs = 500;            // a tap counts only after this long without motion
constexpr uint32_t kDamHoldMs = 300;            // a touch held this long is a dam...
constexpr int kDamMovePx = 20;                  // ...or one that moved this far
constexpr uint32_t kKeepAwakeMs = 60000;        // stay awake this long after touch or a real tilt change
constexpr float kKeepAwakeTiltDeltaG = 0.05f;   // "real": more than any sensor offset drift
constexpr uint32_t kImuStaleMs = 500;           // no new sample for this long: the IMU stopped answering
constexpr uint32_t kDiagnosticsMs = 5000;
constexpr uint32_t kErrorNoticeMs = 2000;       // how long OUT OF MEMORY stays before leaving

// Shake = scatter + thunder.
constexpr float kShakePeakG = 0.9f;
constexpr uint8_t kShakeCrossings = 3;
constexpr uint16_t kShakeMinGapMs = 40;
constexpr uint16_t kShakeMaxGapMs = 200;
constexpr uint16_t kShakeWindowMs = 600;
constexpr uint16_t kShakeRefractoryMs = 1200;

// Overlay: one line of tiny text, drawn once into the canvas and copied over
// the sand column by column while it is visible.
constexpr int kOverlayTextY = 6;
constexpr int kOverlayTextScale = 2;
constexpr int kOverlayRowFirst = 4;
constexpr int kOverlayRowLast = 22;
constexpr int kMessageY = 74;
constexpr int kMessageScale = 3;

// Grain shades: themeWord at these alphas over the background.
constexpr uint8_t kGrainAlpha[rainstick::kGrainShades] = {255, 200, 150};
constexpr uint8_t kDamAlpha = 110;  // themeDim, faint: the finger covers it anyway

constexpr const char *kPrefMaterial = "rs_mat";  // uchar 0..2: index into kMaterials

// Milliseconds from thenMs to nowMs, 0 when thenMs is the later one. The App
// hands every call in one loop pass the same nowMs, taken before a slow
// enter() or a screen flush, so a timestamp from millis() can be "ahead".
uint32_t since(uint32_t nowMs, uint32_t thenMs) {
  const int32_t elapsed = static_cast<int32_t>(nowMs - thenMs);
  return elapsed > 0 ? static_cast<uint32_t>(elapsed) : 0;
}

core::ShakeConfig shakeConfig() {
  core::ShakeConfig config;
  config.peakG = kShakePeakG;
  config.crossings = kShakeCrossings;
  config.minGapMs = kShakeMinGapMs;
  config.maxGapMs = kShakeMaxGapMs;
  config.windowMs = kShakeWindowMs;
  config.refractoryMs = kShakeRefractoryMs;
  return config;
}

class RainstickMode final : public Mode {
 public:
  const char *id() const override { return "rainstick"; }
  const char *label() const override { return "Rainstick"; }

  // True only for kKeepAwakeMs after the last touch or a change of the
  // smoothed tilt: grain motion and a constant sensor offset never count, so
  // a bar lying on a table always goes to standby.
  bool keepAwake() const override { return status_ == Status::Running && awake_; }

  void enter(Host &host, uint32_t nowMs) override {
    exit(host);  // never leak a previous session's buffers or audio task

    if (!MotionSensor::instance().begin()) {
      status_ = Status::NoImu;
      Serial.println("[rainstick] IMU unavailable; nothing to pour with");
      return;  // the framework calls render() next, which shows the message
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
      status_ = Status::OutOfMemory;
      errorSinceMs_ = nowMs;
      return;
    }

    const uint32_t seed = micros() | 1u;
    sim_.attach(grid_, grains_);
    sim_.reset(seed);
    clock_.reset();

    material_ = host.prefs().getUChar(kPrefMaterial, 0);
    if (material_ >= rainstick::kMaterialCount) {
      material_ = 0;
    }
    synth_.reset(seed);
    synth_.setMaterial(material_);
    // No codec, or the task could not start: the mode runs silent and says so.
    audioOk_ = audio::start(&RainSynth::renderThunk, &synth_);

    flip_ = host.prefs().getBool(kPrefAxisFlip, false);
    shake_.configure(shakeConfig());
    shake_.reset();
    tracker_.cancel();
    damOn_ = false;
    inputG_ = 0.0f;
    imuStale_ = false;
    tiltRef_ = 0.0f;
    awake_ = true;
    hintShown_ = false;
    overlayVisible_ = false;
    dirty_ = true;
    cachedCellX_ = -1;
    frameWorstMs_ = 0;
    windowSteps_ = 0;
    windowImpacts_ = 0;

    lastSimMs_ = nowMs;
    lastSampleMs_ = nowMs;
    lastMoveMs_ = nowMs;
    lastActivityMs_ = nowMs;
    lastDiagnosticsMs_ = nowMs;
    lastFrameMs_ = nowMs - kFrameIntervalMs;
    status_ = Status::Running;

    if (!audioOk_) {
      Serial.println("[rainstick] no sound: audio did not start (see [lab-audio])");
      showOverlay(host, "NO SOUND - SPEAKER UNAVAILABLE", nowMs, kErrorOverlayMs);
    }
  }

  // The single cleanup; safe to call twice and from any state.
  void exit(Host &) override {
    audio::stop();  // first: the task must not be mid-render when state goes away
    audioOk_ = false;
    sim_.detach();
    freeBuffers();
    tracker_.cancel();
    damOn_ = false;
    awake_ = false;
    overlayVisible_ = false;
    overlayPixels_ = nullptr;
    status_ = Status::Closed;
  }

  void update(Host &host, uint32_t nowMs) override {
    if (status_ == Status::OutOfMemory) {
      if (since(nowMs, errorSinceMs_) >= kErrorNoticeMs) {
        host.requestExit();
      }
      return;
    }
    if (status_ != Status::Running) {
      return;
    }

    audio::heartbeat(nowMs);
    pollMotion(host, nowMs);
    updateDam(nowMs);
    runSimulation(nowMs);
    updateKeepAwake(nowMs);
    updateOverlay(host, nowMs);
    if (dirty_ && since(nowMs, lastFrameMs_) >= kFrameIntervalMs) {
      drawFrame(host, nowMs);
    }
    logDiagnostics(nowMs);
  }

  void render(Host &host, bool full) override {
    DisplayManager &display = host.display();
    switch (status_) {
      case Status::NoImu:
        showMessage(display, "IMU UNAVAILABLE - BOOT TO EXIT");
        break;
      case Status::OutOfMemory:
        showMessage(display, "OUT OF MEMORY");
        break;
      case Status::Running:
        if (full && overlayVisible_) {
          drawOverlayText(display);  // something else may have painted the canvas
        }
        drawFrame(host, millis());
        break;
      case Status::Closed:
        break;
    }
  }

  // Touch has exactly two meanings: a finger that stays or drags is a dam; a
  // quick tap while the sand is at rest changes the material. No holds, and
  // edge swipes do nothing.
  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (status_ != Status::Running) {
      return;
    }
    lastActivityMs_ = nowMs;
    if (event.gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
      return;
    }
    if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
      return;
    }
    if (!Input::isTouchReleaseGesture(event.gesture)) {
      return;
    }

    const bool tracked = tracker_.active();
    tracker_.cancel();
    if (damOn_) {
      damOn_ = false;
      sim_.clearDam();
      dirty_ = true;
      return;  // a touch that was a dam is never also a tap
    }
    if (tracked && event.gesture == Input::Gesture::Tapped && since(nowMs, lastMoveMs_) >= kTapRestMs) {
      nextMaterial(host, nowMs);
    }
  }

 private:
  enum class Status : uint8_t { Closed, Running, NoImu, OutOfMemory };

  void freeBuffers() {
    if (grid_ != nullptr) {
      heap_caps_free(grid_);
      grid_ = nullptr;
    }
    if (grains_ != nullptr) {
      heap_caps_free(grains_);
      grains_ = nullptr;
    }
  }

  void pollMotion(Host &host, uint32_t nowMs) {
    MotionSample sample;
    if (MotionSensor::instance().poll(nowMs, sample)) {
      lastSampleMs_ = sample.tMs;
      if (imuStale_) {
        imuStale_ = false;
        if (overlaySticky_) {
          overlayVisible_ = false;  // take the IMU READ FAIL line down
        }
        dirty_ = true;
        Serial.println("[rainstick] IMU answering again");
      }
      // Long axis only: no short-axis sign is involved anywhere in this mode.
      inputG_ = longAxisG(sample, host.orientation(), flip_);
      if (shake_.feed(sample.ax, sample.ay, sample.az, sample.tMs)) {
        if (sim_.scatter() > 0) {
          lastMoveMs_ = nowMs;
          dirty_ = true;
        }
        synth_.thunder();
      }
      return;
    }
    if (!imuStale_ && since(nowMs, lastSampleMs_) > kImuStaleMs) {
      // A healthy sensor delivers at least every MotionSensor::kDuplicateTimeoutMs
      // even when still. Do not keep pouring on a stale reading.
      imuStale_ = true;
      inputG_ = 0.0f;
      Serial.println("[rainstick] IMU stopped answering; sand paused (see [lab-imu])");
    }
  }

  void updateDam(uint32_t nowMs) {
    if (!tracker_.active()) {
      return;
    }
    if (!damOn_ && (tracker_.heldMs(nowMs) > kDamHoldMs || std::abs(tracker_.dx()) > kDamMovePx ||
                    std::abs(tracker_.dy()) > kDamMovePx)) {
      damOn_ = true;
    }
    if (!damOn_) {
      return;
    }
    const int cellX = tracker_.x() / rainstick::kCellPx;
    const int cellY = tracker_.y() / rainstick::kCellPx;
    if (!sim_.damActive() || sim_.damX() != cellX || sim_.damY() != cellY) {
      sim_.setDam(cellX, cellY);
      dirty_ = true;
    }
  }

  void runSimulation(uint32_t nowMs) {
    const uint32_t elapsedMs = since(nowMs, lastSimMs_);
    if (elapsedMs == 0) {
      return;
    }
    lastSimMs_ = nowMs;
    const int steps = clock_.advance(elapsedMs);
    for (int step = 0; step < steps; ++step) {
      sim_.step(inputG_);
      uint32_t unplayed = sim_.impactOverflow();
      if (audioOk_) {
        for (int i = 0; i < sim_.impactCount(); ++i) {
          if (!synth_.push(sim_.impacts()[i])) {
            ++unplayed;  // ring full: it becomes part of the noise bed
          }
        }
        synth_.addOverflow(unplayed);
      }
      if (sim_.movedLastStep() > 0) {
        lastMoveMs_ = nowMs;
        dirty_ = true;
      }
      if (sim_.impactCount() > 0) {
        dirty_ = true;  // flashes to draw
      }
      windowImpacts_ += static_cast<uint32_t>(sim_.impactCount()) + sim_.impactOverflow();
    }
    windowSteps_ += static_cast<uint32_t>(steps);
  }

  void updateKeepAwake(uint32_t nowMs) {
    const float tilt = sim_.gravity();
    if (std::fabs(tilt - tiltRef_) > kKeepAwakeTiltDeltaG) {
      tiltRef_ = tilt;
      lastActivityMs_ = nowMs;
    }
    awake_ = since(nowMs, lastActivityMs_) < kKeepAwakeMs;
  }

  void nextMaterial(Host &host, uint32_t nowMs) {
    material_ = static_cast<uint8_t>((material_ + 1) % rainstick::kMaterialCount);
    synth_.setMaterial(material_);
    char text[40];
    if (host.prefs().putUChar(kPrefMaterial, material_) == 0) {
      Serial.println("[rainstick] could not save rs_mat");
      std::snprintf(text, sizeof(text), "%s - NOT SAVED", rainstick::kMaterials[material_].name);
    } else {
      std::snprintf(text, sizeof(text), "%s", rainstick::kMaterials[material_].name);
    }
    showOverlay(host, text, nowMs, kOverlayMs);
  }

  // durationMs 0 keeps the overlay until it is replaced or cleared.
  void showOverlay(Host &host, const char *text, uint32_t nowMs, uint32_t durationMs) {
    std::snprintf(overlayText_, sizeof(overlayText_), "%s", text);
    overlayVisible_ = true;
    overlaySticky_ = durationMs == 0;
    overlayUntilMs_ = nowMs + durationMs;
    drawOverlayText(host.display());
    dirty_ = true;
  }

  void drawOverlayText(DisplayManager &display) {
    display.canvasClear();
    display.canvasTinyTextCentered(overlayText_, kOverlayTextY, display.themeWord(), kOverlayTextScale);
  }

  void updateOverlay(Host &host, uint32_t nowMs) {
    if (overlayVisible_ && !overlaySticky_ && static_cast<int32_t>(nowMs - overlayUntilMs_) >= 0) {
      overlayVisible_ = false;
      dirty_ = true;
    }
    if (overlayVisible_) {
      return;
    }
    if (imuStale_) {
      showOverlay(host, "IMU READ FAIL - SAND PAUSED", nowMs, 0);
    } else if (!hintShown_ && since(nowMs, lastMoveMs_) >= kHintRestMs) {
      hintShown_ = true;
      showOverlay(host, "TILT TO POUR", nowMs, kOverlayMs);
    }
  }

  void showMessage(DisplayManager &display, const char *text) {
    display.canvasClear();
    display.canvasTinyTextCentered(text, kMessageY, display.themeFocus(), kMessageScale);
    display.canvasFlush();
  }

  void drawFrame(Host &host, uint32_t nowMs) {
    DisplayManager &display = host.display();
    // Theme colours every frame, so the night theme stays amber.
    const uint16_t word = display.themeWord();
    palette_.background = DisplayManager::toPanel(display.themeBackground());
    palette_.solid = DisplayManager::toPanel(display.themeDim());
    for (int shade = 0; shade < rainstick::kGrainShades; ++shade) {
      palette_.grain[shade] = DisplayManager::toPanel(display.blend(word, kGrainAlpha[shade]));
    }
    palette_.flash = DisplayManager::toPanel(display.themeFocus());
    palette_.dam = DisplayManager::toPanel(display.blend(display.themeDim(), kDamAlpha));
    overlayPixels_ = overlayVisible_ ? display.canvasPixels() : nullptr;
    overlayStride_ = display.canvasStride();
    cachedCellX_ = -1;

    lastFrameMs_ = nowMs;
    const uint32_t startUs = micros();
    display.flushColumnsDirect(0, rainstick::kScreenHeightPx, &RainstickMode::columnThunk, this);
    const uint32_t frameMs = (micros() - startUs + 500u) / 1000u;
    frameWorstMs_ = frameMs > frameWorstMs_ ? frameMs : frameWorstMs_;

    // Flashes last one frame; if there were any, the next frame redraws those
    // grains in their own colour.
    dirty_ = sim_.clearFlashes();
  }

  static void columnThunk(void *ctx, int x, int yStart, int count, uint16_t *panelPixels) {
    static_cast<RainstickMode *>(ctx)->column(x, yStart, count, panelPixels);
  }

  // One screen column straight from the grid: no frame buffer is read except
  // the overlay rows of the canvas.
  void column(int x, int yStart, int count, uint16_t *out) {
    const int cellX = x / rainstick::kCellPx;
    const bool cacheable = yStart == 0 && count == rainstick::kScreenHeightPx;
    if (cacheable && cellX == cachedCellX_) {
      std::memcpy(out, columnCache_, sizeof(columnCache_));  // the cell's other pixel column
    } else {
      rainstick::rasterColumn(sim_, palette_, x, yStart, count, out);
      if (cacheable) {
        std::memcpy(columnCache_, out, sizeof(columnCache_));
        cachedCellX_ = cellX;
      }
    }
    if (overlayPixels_ != nullptr && x >= 0 && x < rainstick::kScreenWidthPx) {
      const int first = yStart > kOverlayRowFirst ? yStart : kOverlayRowFirst;
      const int last = yStart + count - 1 < kOverlayRowLast ? yStart + count - 1 : kOverlayRowLast;
      for (int y = first; y <= last; ++y) {
        out[y - yStart] = overlayPixels_[static_cast<size_t>(y) * overlayStride_ + x];
      }
    }
  }

  void logDiagnostics(uint32_t nowMs) {
    if (since(nowMs, lastDiagnosticsMs_) < kDiagnosticsMs) {
      return;
    }
    lastDiagnosticsMs_ = nowMs;
    Serial.printf("[rainstick] frame=%u ms steps=%u imu=%.0f Hz impacts=%u\n", static_cast<unsigned>(frameWorstMs_),
                  static_cast<unsigned>(windowSteps_), MotionSensor::instance().measuredRateHz(),
                  static_cast<unsigned>(windowImpacts_));
    frameWorstMs_ = 0;
    windowSteps_ = 0;
    windowImpacts_ = 0;
  }

  Status status_ = Status::Closed;
  uint8_t *grid_ = nullptr;
  Grain *grains_ = nullptr;
  SandSim sim_;
  rainstick::StepClock clock_;
  RainSynth synth_;  // lives as long as the mode object: an audio task that is slow to stop still has it
  core::ShakeDetector shake_;
  core::TouchTracker tracker_;
  rainstick::SandPalette palette_;

  uint8_t material_ = 0;
  bool audioOk_ = false;
  bool flip_ = false;
  bool damOn_ = false;
  bool imuStale_ = false;
  bool awake_ = false;
  bool hintShown_ = false;
  bool dirty_ = false;
  bool overlayVisible_ = false;
  bool overlaySticky_ = false;
  float inputG_ = 0.0f;
  float tiltRef_ = 0.0f;

  uint32_t lastSimMs_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastMoveMs_ = 0;
  uint32_t lastActivityMs_ = 0;
  uint32_t lastFrameMs_ = 0;
  uint32_t lastDiagnosticsMs_ = 0;
  uint32_t overlayUntilMs_ = 0;
  uint32_t errorSinceMs_ = 0;
  uint32_t frameWorstMs_ = 0;
  uint32_t windowSteps_ = 0;
  uint32_t windowImpacts_ = 0;

  char overlayText_[40] = {};
  const uint16_t *overlayPixels_ = nullptr;
  int overlayStride_ = 0;
  int cachedCellX_ = -1;
  uint16_t columnCache_[rainstick::kScreenHeightPx] = {};
};

}  // namespace

Mode &rainstickMode() {
  static RainstickMode mode;
  return mode;
}

}  // namespace lab
