#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "lab/core/Rng.h"
#include "lab/rainstick/core/Impact.h"
#include "lab/rainstick/core/RainstickTuning.h"

// Rainstick sound: every collision the sand reports becomes a short damped
// resonator voice, synthesised live. Arduino-free, single precision only (the
// ESP32-S3 has no double FPU), no heap.
//
// Threading: push(), addOverflow(), thunder() and setMaterial() belong to the
// main loop; render() belongs to the audio task. They meet only in a
// single-producer single-consumer ring and a few atomics, so the audio task
// never reads simulation state and never blocks.
namespace lab::rainstick {

constexpr uint32_t kSynthSampleRateHz = 16000;
constexpr size_t kImpactRingSize = 64;  // power of two
constexpr int kVoiceCount = 10;
constexpr float kMaxFreqHz = 5500.0f;   // nothing is tuned above this
constexpr float kMinFreqHz = 100.0f;

// --- Level -----------------------------------------------------------------
// The DAC runs at 0 dB and the speaker rattles above 0.45 of full scale, so
// the output is kOutputPeak * x / (1 + |x|): it cannot reach kOutputPeak for
// any input, with one voice or with all ten.
constexpr float kOutputPeak = 0.45f;
constexpr int16_t kOutputPeakCounts = 14746;  // ceil(0.45 * 32767); |sample| stays below it
// A voice is freed when it has fallen this far (60 dB): Material::decayMs.
constexpr float kDecayLn = 6.9078f;

// --- Materials -------------------------------------------------------------
enum class Voicing : uint8_t {
  Scale,  // pitch from kPentatonicHz by position along the bar
  Noise,  // struck with a noise burst at a random centre in fMinHz..fMaxHz
  Swept,  // fMinHz..fMaxHz by position, +/- kPitchJitter
};

struct Material {
  const char *name;
  Voicing voicing;
  float fMinHz;                 // 0 for Scale
  float fMaxHz;                 // 0 for Scale
  float decayMs;                // time for a voice to fall 60 dB
  uint8_t maxTriggersPerBlock;  // voices started per block; the rest feed the noise bed
  uint8_t glowDecayPerFrame;    // how fast a struck peg fades on screen (255: one frame)
};

constexpr int kMaterialCount = 3;
extern const Material kMaterials[kMaterialCount];

// The C major five-note scale, C6 to E7: a pour plays a glissando along the bar.
constexpr int kPentatonicNotes = 8;
constexpr float kPentatonicHz[kPentatonicNotes] = {1046.5f, 1174.7f, 1318.5f, 1568.0f,
                                                   1760.0f, 2093.0f, 2349.3f, 2637.0f};
constexpr float kPitchJitter = 0.08f;            // SEEDS: +/- 8 % around the by-position pitch
constexpr uint16_t kNoiseExciteSamples = 24;     // RAIN: 1.5 ms noise burst into the resonator

class RainSynth {
 public:
  RainSynth() { reset(1); }

  // Clears everything. Main loop, and only while no audio task is rendering.
  void reset(uint32_t seed);

  // --- main loop ---
  // False when the ring is full: count that impact as overflow instead.
  bool push(const Impact &impact);
  void addOverflow(uint32_t count);
  void thunder();
  void setMaterial(uint8_t index);
  uint8_t material() const { return material_.load(std::memory_order_relaxed); }

  // --- audio task ---
  void render(int16_t *mono, size_t frames);
  static void renderThunk(void *ctx, int16_t *mono, size_t frames) {
    static_cast<RainSynth *>(ctx)->render(mono, frames);
  }

  // True when nothing is sounding and nothing is queued (tests).
  bool idle() const;
  // Audio-task state, for the host tests.
  int activeVoices() const;
  float bedTarget() const { return bedTarget_; }

 private:
  struct Voice {
    float y1 = 0.0f;
    float y2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float excite = 0.0f;       // impulse size, or noise gain
    uint16_t exciteLeft = 0;   // excitation samples still to feed
    uint16_t samplesLeft = 0;  // 0 = free
    bool noise = false;
  };

  bool pop(Impact &impact);
  void trigger(const Impact &impact);
  Voice &pickVoice();
  float noise() {
    return static_cast<float>(static_cast<int32_t>(rng_.next())) * (1.0f / 2147483648.0f);
  }

  // Shared between the two threads.
  Impact ring_[kImpactRingSize];
  std::atomic<uint32_t> head_{0};  // written by the main loop
  std::atomic<uint32_t> tail_{0};  // written by the audio task
  std::atomic<uint32_t> overflow_{0};
  std::atomic<uint32_t> thunderRequests_{0};
  std::atomic<uint8_t> material_{0};

  // Audio task only.
  Voice voices_[kVoiceCount];
  core::Rng rng_;
  float bedLevel_ = 0.0f;
  float bedTarget_ = 0.0f;
  float bedLow1_ = 0.0f;
  float bedLow2_ = 0.0f;
  float bedHighPassAlpha_ = 0.0f;
  float bedLowPassAlpha_ = 0.0f;
  uint32_t thunderSeen_ = 0;
  uint32_t thunderLeft_ = 0;
  float thunderY1_ = 0.0f;
  float thunderY2_ = 0.0f;
  float thunderA1_ = 0.0f;
  float thunderA2_ = 0.0f;
  float thunderInputGain_ = 0.0f;
};

}  // namespace lab::rainstick
