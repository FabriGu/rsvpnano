#include "lab/rainstick/core/RainSynth.h"

#include <cmath>

#include "lab/core/MotionMath.h"

namespace lab::rainstick {

// decayMs is the time for a voice to fall 60 dB, after which it is freed, so
// "silent" really is all zeros a moment after the sand stops.
const Material kMaterials[kMaterialCount] = {
    // name    voicing          fMinHz   fMaxHz  decayMs  triggers/block  glow fade/frame
    {"CHIMES", Voicing::Scale, 0.0f, 0.0f, 90.0f, 3, 85},  // a peg stays lit about 3 frames
    {"RAIN", Voicing::Noise, 2000.0f, 5500.0f, 9.0f, 16, 255},
    {"SEEDS", Voicing::Swept, 700.0f, 1800.0f, 14.0f, 8, 255},
};

namespace {

constexpr float kSampleRate = static_cast<float>(kSynthSampleRateHz);
constexpr float kTwoPi = 6.2831853f;
constexpr float kPi = 3.1415927f;
constexpr float kSamplesPerMs = kSampleRate / 1000.0f;
constexpr uint32_t kThunderSamples = static_cast<uint32_t>(kThunderMs * kSamplesPerMs);
constexpr uint32_t kThunderAttackSamples = static_cast<uint32_t>(kThunderAttackMs * kSamplesPerMs);
constexpr float kBedUpPerSample = kBedGainCap / (kBedAttackMs * kSamplesPerMs);
constexpr float kBedDownPerSample = kBedGainCap / (kBedReleaseMs * kSamplesPerMs);
constexpr float kUniformNoiseRms = 0.57735f;  // of noise(): uniform in [-1, 1)
constexpr float kMinDecaySamples = 8.0f;
constexpr float kMaxDecaySamples = 16000.0f;

float onePoleAlpha(float cutoffHz) { return 1.0f - std::exp(-kTwoPi * cutoffHz / kSampleRate); }

using core::clampf;

const Material &materialAt(uint8_t index) { return kMaterials[index < kMaterialCount ? index : 0]; }

}  // namespace

void RainSynth::reset(uint32_t seed) {
  head_.store(0, std::memory_order_relaxed);
  tail_.store(0, std::memory_order_relaxed);
  overflow_.store(0, std::memory_order_relaxed);
  thunderRequests_.store(0, std::memory_order_relaxed);
  for (Voice &voice : voices_) {
    voice = Voice{};
  }
  rng_.reseed(seed);
  bedLevel_ = 0.0f;
  bedTarget_ = 0.0f;
  bedLow1_ = 0.0f;
  bedLow2_ = 0.0f;
  bedHighPassAlpha_ = onePoleAlpha(kBedHighPassHz);
  bedLowPassAlpha_ = onePoleAlpha(kMaxFreqHz);
  thunderSeen_ = 0;
  thunderLeft_ = 0;
  thunderY1_ = 0.0f;
  thunderY2_ = 0.0f;

  // Two-pole resonator at kThunderHz. inputGain scales white noise so the
  // resonator's output has unit RMS (variance of an AR(2) process).
  const float r = std::exp(-kPi * kThunderBandwidthHz / kSampleRate);
  const float w = kTwoPi * kThunderHz / kSampleRate;
  const float r2 = r * r;
  thunderA1_ = 2.0f * r * std::cos(w);
  thunderA2_ = r2;
  const float powerGain = (1.0f + r2) / ((1.0f - r2) * (1.0f + r2 * r2 - 2.0f * r2 * std::cos(2.0f * w)));
  thunderInputGain_ = 1.0f / (kUniformNoiseRms * std::sqrt(powerGain));
}

bool RainSynth::push(const Impact &impact) {
  const uint32_t head = head_.load(std::memory_order_relaxed);
  const uint32_t tail = tail_.load(std::memory_order_acquire);
  if (head - tail >= kImpactRingSize) {
    return false;
  }
  ring_[head & (kImpactRingSize - 1)] = impact;
  head_.store(head + 1, std::memory_order_release);
  return true;
}

bool RainSynth::pop(Impact &impact) {
  const uint32_t tail = tail_.load(std::memory_order_relaxed);
  if (tail == head_.load(std::memory_order_acquire)) {
    return false;
  }
  impact = ring_[tail & (kImpactRingSize - 1)];
  tail_.store(tail + 1, std::memory_order_release);
  return true;
}

void RainSynth::addOverflow(uint32_t count) {
  if (count != 0) {
    overflow_.fetch_add(count, std::memory_order_relaxed);
  }
}

void RainSynth::thunder() { thunderRequests_.fetch_add(1, std::memory_order_release); }

void RainSynth::setMaterial(uint8_t index) {
  material_.store(index < kMaterialCount ? index : 0, std::memory_order_relaxed);
}

bool RainSynth::idle() const {
  if (head_.load(std::memory_order_acquire) != tail_.load(std::memory_order_acquire) ||
      bedLevel_ > 0.0f || thunderLeft_ != 0 ||
      thunderRequests_.load(std::memory_order_acquire) != thunderSeen_ ||
      overflow_.load(std::memory_order_acquire) != 0) {
    return false;
  }
  for (const Voice &voice : voices_) {
    if (voice.samplesLeft != 0) {
      return false;
    }
  }
  return true;
}

int RainSynth::activeVoices() const {
  int count = 0;
  for (const Voice &voice : voices_) {
    count += voice.samplesLeft != 0 ? 1 : 0;
  }
  return count;
}

// A free voice, else the quietest one: stealing it is the least audible cut.
RainSynth::Voice &RainSynth::pickVoice() {
  Voice *quietest = &voices_[0];
  float quietestLevel = 0.0f;
  for (Voice &candidate : voices_) {
    if (candidate.samplesLeft == 0) {
      return candidate;
    }
    const float level = std::fabs(candidate.y1) + std::fabs(candidate.y2);
    if (&candidate == &voices_[0] || level < quietestLevel) {
      quietest = &candidate;
      quietestLevel = level;
    }
  }
  return *quietest;
}

void RainSynth::trigger(const Impact &impact) {
  const Material &material = materialAt(material_.load(std::memory_order_relaxed));
  const uint32_t xCell = impact.xCell < kImpactXCells ? impact.xCell : kImpactXCells - 1u;
  const bool noiseBurst = material.voicing == Voicing::Noise;

  float freq = 0.0f;
  switch (material.voicing) {
    case Voicing::Scale:
      freq = kPentatonicHz[xCell * kPentatonicNotes / kImpactXCells];
      break;
    case Voicing::Noise:
      freq = material.fMinHz + (material.fMaxHz - material.fMinHz) * rng_.unit();
      break;
    case Voicing::Swept: {
      const float position = static_cast<float>(xCell) / static_cast<float>(kImpactXCells - 1);
      freq = (material.fMinHz + (material.fMaxHz - material.fMinHz) * position) *
             (1.0f + kPitchJitter * rng_.bipolar());
      break;
    }
  }
  float amp = kMinImpactAmp + (1.0f - kMinImpactAmp) * static_cast<float>(impact.energy) * (1.0f / 255.0f);
  if (impact.kind == ImpactKind::Pile) {
    freq *= kPilePitchRatio;
    amp *= kPileGain;
  }
  freq = clampf(freq, kMinFreqHz, kMaxFreqHz);
  Voice *voice = &pickVoice();

  // y[n] = x[n] + a1 y[n-1] - a2 y[n-2]: an impulse of amp * sin(w) rings as
  // amp * r^n * sin((n + 1) w), so `amp` is the voice's peak.
  const float decaySamples = clampf(material.decayMs * kSamplesPerMs, kMinDecaySamples, kMaxDecaySamples);
  const float r = std::exp(-kDecayLn / decaySamples);
  const float w = kTwoPi * freq / kSampleRate;
  const float impulse = amp * std::sin(w);
  voice->a1 = 2.0f * r * std::cos(w);
  voice->a2 = r * r;
  voice->y1 = 0.0f;  // a stolen voice restarts from silence, so no voice ever exceeds its amp
  voice->y2 = 0.0f;
  voice->noise = noiseBurst;
  if (noiseBurst) {
    // A burst of K random impulses adds up to about sqrt(K) of one.
    voice->exciteLeft = kNoiseExciteSamples;
    voice->excite = impulse / (kUniformNoiseRms * std::sqrt(static_cast<float>(kNoiseExciteSamples)));
  } else {
    voice->exciteLeft = 1;
    voice->excite = impulse;
  }
  voice->samplesLeft = static_cast<uint16_t>(static_cast<uint32_t>(decaySamples) + voice->exciteLeft);
}

void RainSynth::render(int16_t *mono, size_t frames) {
  if (mono == nullptr || frames == 0) {
    return;
  }

  // Take half of what is waiting (at least one). The material plays up to its
  // own cap as voices, spread across the block; the rest joins the noise bed.
  const uint32_t pending = head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed);
  uint32_t triggers = (pending + 1u) / 2u;
  if (triggers > kMaxTriggersPerBlock) {
    triggers = kMaxTriggersPerBlock;
  }
  const uint32_t cap = materialAt(material_.load(std::memory_order_relaxed)).maxTriggersPerBlock;
  uint32_t toBed = 0;
  for (Impact skipped; triggers > cap && pop(skipped); --triggers) {
    ++toBed;
  }
  uint32_t triggered = 0;

  const uint32_t overflow = overflow_.exchange(0, std::memory_order_acq_rel) + toBed;
  bedTarget_ = clampf(static_cast<float>(overflow) * (kBedGainCap / kBedFullOverflowPerBlock), 0.0f,
                          kBedGainCap);

  const uint32_t thunderRequests = thunderRequests_.load(std::memory_order_acquire);
  if (thunderRequests != thunderSeen_) {
    thunderSeen_ = thunderRequests;
    thunderLeft_ = kThunderSamples;
  }

  for (size_t i = 0; i < frames; ++i) {
    while (triggered < triggers && i * triggers >= static_cast<size_t>(triggered) * frames) {
      Impact impact;
      if (!pop(impact)) {
        triggers = triggered;
        break;
      }
      trigger(impact);
      ++triggered;
    }

    float mix = 0.0f;
    for (Voice &voice : voices_) {
      if (voice.samplesLeft == 0) {
        continue;
      }
      float x = 0.0f;
      if (voice.exciteLeft != 0) {
        x = voice.noise ? voice.excite * noise() : voice.excite;
        --voice.exciteLeft;
      }
      const float y = x + voice.a1 * voice.y1 - voice.a2 * voice.y2;
      voice.y2 = voice.y1;
      voice.y1 = y;
      mix += y;
      if (--voice.samplesLeft == 0) {
        voice.y1 = 0.0f;
        voice.y2 = 0.0f;
      }
    }
    mix *= kVoiceMixGain;

    // Noise bed: linear attack and release, so it reaches exact silence.
    if (bedLevel_ < bedTarget_) {
      bedLevel_ += kBedUpPerSample;
      if (bedLevel_ > bedTarget_) {
        bedLevel_ = bedTarget_;
      }
    } else if (bedLevel_ > bedTarget_) {
      bedLevel_ -= kBedDownPerSample;
      if (bedLevel_ < bedTarget_) {
        bedLevel_ = bedTarget_;
      }
    }
    if (bedLevel_ > 0.0f) {
      // White noise, high-passed at kBedHighPassHz, rolled off above kMaxFreqHz.
      const float white = noise();
      bedLow1_ += bedHighPassAlpha_ * (white - bedLow1_);
      bedLow2_ += bedLowPassAlpha_ * ((white - bedLow1_) - bedLow2_);
      mix += bedLow2_ * kBedMakeupGain * bedLevel_;
    } else {
      bedLow1_ = 0.0f;
      bedLow2_ = 0.0f;
    }

    // Thunder: noise through the kThunderHz resonator, shaped at the output.
    if (thunderLeft_ != 0) {
      const float y = thunderInputGain_ * noise() + thunderA1_ * thunderY1_ - thunderA2_ * thunderY2_;
      thunderY2_ = thunderY1_;
      thunderY1_ = y;
      const uint32_t position = kThunderSamples - thunderLeft_;
      const float envelope =
          position < kThunderAttackSamples
              ? static_cast<float>(position) / static_cast<float>(kThunderAttackSamples)
              : static_cast<float>(thunderLeft_) / static_cast<float>(kThunderSamples - kThunderAttackSamples);
      mix += y * envelope * kThunderGain;
      if (--thunderLeft_ == 0) {
        thunderY1_ = 0.0f;
        thunderY2_ = 0.0f;
      }
    }

    // Soft clip: |shaped| < 1 for any mix, so |sample| < kOutputPeakCounts.
    const float shaped = mix / (1.0f + std::fabs(mix));
    mono[i] = static_cast<int16_t>(shaped * (kOutputPeak * 32767.0f));
  }
}

}  // namespace lab::rainstick
