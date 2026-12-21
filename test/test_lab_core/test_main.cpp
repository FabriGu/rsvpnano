#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "lab/core/ClockMath.h"
#include "lab/core/Cues.h"
#include "lab/core/LabFormat.h"
#include "lab/core/MotionMath.h"
#include "lab/core/NoteSequencer.h"
#include "lab/core/Rng.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TinyText.h"
#include "lab/core/TouchGesture.h"

using lab::core::ShakeConfig;
using lab::core::ShakeDetector;

namespace {

constexpr float kPi = 3.14159265f;
constexpr uint32_t kSampleMs = 8;  // MotionSensor::kSamplePeriodMs

// The configurations the picks ship with (see the pick specs).
ShakeConfig quakeConfig() {  // Bar Crawl
  ShakeConfig config;
  config.peakG = 0.6f;
  config.crossings = 3;
  config.minGapMs = 40;
  config.maxGapMs = 200;
  config.windowMs = 500;
  config.refractoryMs = 800;
  config.suspectG = 0.3f;
  return config;
}

ShakeConfig strictConfig() {  // Keepsake
  ShakeConfig config;
  config.peakG = 1.2f;
  config.crossings = 4;
  config.minGapMs = 50;
  config.maxGapMs = 140;
  config.windowMs = 600;
  config.refractoryMs = 1500;
  config.gravityTauMs = 500;
  return config;
}

ShakeConfig scatterConfig() {  // Rainstick
  ShakeConfig config;
  config.peakG = 0.9f;
  config.crossings = 3;
  config.minGapMs = 40;
  config.maxGapMs = 200;
  config.windowMs = 600;
  config.refractoryMs = 1200;
  return config;
}

// Lets the detector settle on "flat on a table" before a scenario starts.
uint32_t settle(ShakeDetector &detector, uint32_t fromMs, uint32_t durationMs, float ax = 0.0f,
                float ay = 0.0f, float az = 1.0f) {
  uint32_t t = fromMs;
  for (; t < fromMs + durationMs; t += kSampleMs) {
    TEST_ASSERT_FALSE(detector.feed(ax, ay, az, t));
  }
  return t;
}

// Feeds a sine of `amplitudeG` at `hz` on the Y axis; returns how many times
// the detector fired. `holeEveryMs` > 0 drops `holeMs` of samples per period,
// which is what a display flush does to the stream.
int feedSine(ShakeDetector &detector, uint32_t startMs, uint32_t durationMs, float hz,
             float amplitudeG, uint32_t holeEveryMs = 0, uint32_t holeMs = 0,
             uint32_t *firstFireMs = nullptr) {
  int fired = 0;
  for (uint32_t t = startMs; t < startMs + durationMs; t += kSampleMs) {
    const uint32_t local = t - startMs;
    if (holeEveryMs > 0 && (local % holeEveryMs) < holeMs) {
      continue;
    }
    const float value = amplitudeG * std::sin(2.0f * kPi * hz * static_cast<float>(local) / 1000.0f);
    if (detector.feed(0.0f, value, 1.0f, t)) {
      if (fired == 0 && firstFireMs != nullptr) {
        *firstFireMs = t;
      }
      ++fired;
    }
  }
  return fired;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------------------
// ShakeDetector: things that must NOT fire
// ---------------------------------------------------------------------------

void test_shake_rejects_set_down_bump() {
  const ShakeConfig configs[] = {quakeConfig(), strictConfig(), scatterConfig()};
  const float amplitudes[] = {1.0f, 3.0f, 8.0f};
  for (const ShakeConfig &config : configs) {
    for (float amplitude : amplitudes) {
      ShakeDetector detector(config);
      uint32_t t = settle(detector, 0, 1000);
      // 40 ms half-sine bump on Z, sampled at 4 ms so its shape is seen.
      for (uint32_t local = 0; local <= 40; local += 4) {
        const float bump = amplitude * std::sin(kPi * static_cast<float>(local) / 40.0f);
        TEST_ASSERT_FALSE(detector.feed(0.0f, 0.0f, 1.0f + bump, t + local));
      }
      settle(detector, t + 48, 2000);
    }
  }
}

void test_shake_rejects_tilt_reversal_with_lateral_noise() {
  ShakeDetector detector(quakeConfig());
  lab::core::Rng noise(1234);
  const float startDeg = 24.0f;
  const float endDeg = -24.0f;
  auto feedTilt = [&](float degrees, uint32_t t) {
    const float radians = degrees * kPi / 180.0f;
    const bool fired = detector.feed(std::sin(radians), 0.2f * noise.bipolar(), std::cos(radians), t);
    TEST_ASSERT_FALSE(fired);
  };

  uint32_t t = 0;
  for (; t < 1000; t += kSampleMs) {
    feedTilt(startDeg, t);
  }
  const uint32_t reversalStart = t;
  for (; t < reversalStart + 150; t += kSampleMs) {
    const float progress = static_cast<float>(t - reversalStart) / 150.0f;
    feedTilt(startDeg + (endDeg - startDeg) * progress, t);
  }
  for (; t < reversalStart + 2000; t += kSampleMs) {
    feedTilt(endDeg, t);
  }
  // And straight back again, which is the worst a rocking hand does.
  const uint32_t backStart = t;
  for (; t < backStart + 150; t += kSampleMs) {
    const float progress = static_cast<float>(t - backStart) / 150.0f;
    feedTilt(endDeg + (startDeg - endDeg) * progress, t);
  }
  for (; t < backStart + 2000; t += kSampleMs) {
    feedTilt(startDeg, t);
  }
}

void test_shake_rejects_duplicated_samples() {
  // One up-down knock where the sensor hands back each value several times: the
  // same timestamp repeated, and the same value at later timestamps. A detector
  // that counts samples instead of zone entries would see a shake here.
  const ShakeConfig configs[] = {quakeConfig(), strictConfig(), scatterConfig()};
  for (const ShakeConfig &config : configs) {
    ShakeDetector detector(config);
    uint32_t t = settle(detector, 0, 1000);
    for (int repeat = 0; repeat < 6; ++repeat) {
      TEST_ASSERT_FALSE(detector.feed(0.0f, 2.5f, 1.0f, t));  // identical timestamp
    }
    for (int hold = 0; hold < 8; ++hold) {
      t += kSampleMs;
      TEST_ASSERT_FALSE(detector.feed(0.0f, 2.5f, 1.0f, t));  // stale value, new time
    }
    for (int hold = 0; hold < 8; ++hold) {
      t += kSampleMs;
      for (int repeat = 0; repeat < 4; ++repeat) {
        TEST_ASSERT_FALSE(detector.feed(0.0f, -2.5f, 1.0f, t));
      }
    }
    settle(detector, t + kSampleMs, 2000);
  }
}

void test_shake_strict_rejects_walk_and_jog() {
  struct Gait {
    float hz;
    float amplitudeG;
  };
  // Brisk walking and jogging, at and well above realistic amplitudes: they
  // must fail on timing, not only on level.
  const Gait gaits[] = {{2.5f, 0.8f}, {2.5f, 2.0f}, {3.0f, 1.5f}, {3.0f, 2.5f}};
  for (const Gait &gait : gaits) {
    ShakeDetector detector(strictConfig());
    const uint32_t t = settle(detector, 0, 1000);
    TEST_ASSERT_EQUAL_INT(0, feedSine(detector, t, 6000, gait.hz, gait.amplitudeG));
  }
}

void test_shake_ignores_stillness_and_stale_stream() {
  ShakeDetector detector(quakeConfig());
  uint32_t t = settle(detector, 0, 500);
  // The stream stops for two seconds while the device is turned over; the
  // first sample back must not be read as a crossing.
  t += 2000;
  settle(detector, t, 1000, 0.0f, 0.0f, -1.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, -1.0f, detector.gravity().z);
}

// ---------------------------------------------------------------------------
// ShakeDetector: things that MUST fire
// ---------------------------------------------------------------------------

void test_shake_quake_accepts_4_to_7_hz() {
  const float frequencies[] = {4.0f, 5.0f, 6.0f, 7.0f};
  for (float hz : frequencies) {
    ShakeDetector detector(quakeConfig());
    const uint32_t t = settle(detector, 0, 1000);
    uint32_t firedAt = 0;
    const int fired = feedSine(detector, t, 700, hz, 0.8f, 0, 0, &firedAt);
    TEST_ASSERT_EQUAL_INT(1, fired);  // once, then refractory
    // Three crossings are about one full cycle after the first one.
    TEST_ASSERT_TRUE(firedAt - t <= 450);
    // Onset is the first crossing, inside the first half cycle of the shake.
    TEST_ASSERT_TRUE(detector.onsetMs() >= t);
    TEST_ASSERT_TRUE(detector.onsetMs() - t <= static_cast<uint32_t>(500.0f / hz));
    TEST_ASSERT_TRUE(detector.onsetMs() < firedAt);
  }
}

void test_shake_strict_accepts_5hz_2g() {
  ShakeDetector detector(strictConfig());
  const uint32_t t = settle(detector, 0, 1000);
  TEST_ASSERT_EQUAL_INT(1, feedSine(detector, t, 900, 5.0f, 2.0f));
}

void test_shake_tolerates_40ms_sample_holes() {
  // Every phase of a 40 ms hole against a 5 Hz shake.
  const uint32_t holePeriods[] = {96, 104, 120, 136, 152, 168, 200};
  for (uint32_t holeEveryMs : holePeriods) {
    ShakeDetector strict(strictConfig());
    uint32_t t = settle(strict, 0, 1000);
    TEST_ASSERT_TRUE_MESSAGE(feedSine(strict, t, 1500, 5.0f, 2.0f, holeEveryMs, 40) >= 1,
                             "strict config missed a 5 Hz 2 g shake with 40 ms holes");

    ShakeDetector quake(quakeConfig());
    t = settle(quake, 0, 1000);
    TEST_ASSERT_TRUE_MESSAGE(feedSine(quake, t, 1500, 5.0f, 0.9f, holeEveryMs, 40) >= 1,
                             "quake config missed a 5 Hz shake with 40 ms holes");
  }
}

void test_shake_refractory_blocks_retrigger() {
  ShakeDetector detector(quakeConfig());
  const uint32_t t = settle(detector, 0, 1000);
  // 700 ms of shaking is shorter than the 800 ms refractory: exactly one fire.
  TEST_ASSERT_EQUAL_INT(1, feedSine(detector, t, 700, 5.0f, 1.0f));
  // A continuous 3 s shake fires again once the refractory has passed.
  ShakeDetector longDetector(quakeConfig());
  const uint32_t t2 = settle(longDetector, 0, 1000);
  const int fired = feedSine(longDetector, t2, 3000, 5.0f, 1.0f);
  TEST_ASSERT_TRUE(fired >= 2 && fired <= 4);
}

void test_shake_accepts_oblique_axis() {
  // A shake at 45 degrees between two sensor axes is 0.57 g on each: it must
  // be judged on its own axis, not per sensor axis.
  ShakeDetector detector(quakeConfig());
  uint32_t t = settle(detector, 0, 1000);
  int fired = 0;
  for (uint32_t local = 0; local < 700; local += kSampleMs) {
    const float value = 0.8f * std::sin(2.0f * kPi * 5.0f * static_cast<float>(local) / 1000.0f);
    if (detector.feed(value * 0.7071f, value * 0.7071f, 1.0f, t + local)) {
      ++fired;
    }
  }
  TEST_ASSERT_EQUAL_INT(1, fired);
}

void test_shake_suspect_flag() {
  ShakeDetector detector(quakeConfig());
  uint32_t t = settle(detector, 0, 1000);
  TEST_ASSERT_FALSE(detector.suspect(t));

  // A 0.4 g jolt is above suspectG (0.3) but below peakG (0.6).
  detector.feed(0.4f, 0.0f, 1.0f, t);
  TEST_ASSERT_TRUE(detector.suspect(t));
  TEST_ASSERT_TRUE(detector.suspect(t + lab::core::kShakeSuspectHoldMs));
  TEST_ASSERT_FALSE(detector.suspect(t + lab::core::kShakeSuspectHoldMs + 1));

  // With suspectG disabled only an open crossing sequence counts.
  ShakeConfig config = quakeConfig();
  config.suspectG = 0.0f;
  ShakeDetector plain(config);
  t = settle(plain, 0, 1000);
  plain.feed(0.4f, 0.0f, 1.0f, t);
  TEST_ASSERT_FALSE(plain.suspect(t));
  plain.feed(0.9f, 0.0f, 1.0f, t + kSampleMs);
  TEST_ASSERT_TRUE(plain.suspect(t + kSampleMs));
  TEST_ASSERT_FALSE(plain.suspect(t + kSampleMs + config.maxGapMs + 1));
}

void test_gravity_tracks_slow_tilt() {
  ShakeDetector detector(quakeConfig());
  settle(detector, 0, 2000, 0.5f, 0.0f, 0.866f);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.5f, detector.gravity().x);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.866f, detector.gravity().z);
}

// ---------------------------------------------------------------------------
// MotionMath
// ---------------------------------------------------------------------------

void test_long_axis_sign_for_both_orientations_and_flip() {
  // LandscapeFlipped (the default): +ax pours toward +x.
  TEST_ASSERT_EQUAL_INT(1, lab::core::longAxisSign(true, false));
  TEST_ASSERT_EQUAL_INT(-1, lab::core::longAxisSign(false, false));
  // The Motion check flip inverts both.
  TEST_ASSERT_EQUAL_INT(-1, lab::core::longAxisSign(true, true));
  TEST_ASSERT_EQUAL_INT(1, lab::core::longAxisSign(false, true));

  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.5f, lab::core::longAxisG(0.5f, true, false));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, -0.5f, lab::core::longAxisG(0.5f, false, false));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, -0.5f, lab::core::longAxisG(0.5f, true, true));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.5f, lab::core::longAxisG(0.5f, false, true));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f, lab::core::longAxisG(0.0f, true, false));
}

void test_low_pass_uses_elapsed_time() {
  // One 80 ms step and ten 8 ms steps must land in the same place within a
  // few percent: the filter follows time, not sample count.
  lab::core::LowPass coarse;
  coarse.update(0.0f, 0.0f, 80.0f);
  coarse.update(1.0f, 80.0f, 80.0f);

  lab::core::LowPass fine;
  fine.update(0.0f, 0.0f, 80.0f);
  for (int i = 0; i < 10; ++i) {
    fine.update(1.0f, 8.0f, 80.0f);
  }
  TEST_ASSERT_FLOAT_WITHIN(0.13f, fine.value(), coarse.value());
  TEST_ASSERT_TRUE(fine.value() > 0.55f && fine.value() < 0.70f);  // 1 - e^-1 = 0.63

  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f, lab::core::lowPassAlpha(0.0f, 80.0f));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1.0f, lab::core::lowPassAlpha(8.0f, 0.0f));
}

void test_tilt_degrees() {
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 30.0f, lab::core::tiltDegrees(0.5f, 1.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, -30.0f, lab::core::tiltDegrees(-0.5f, 1.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 90.0f, lab::core::tiltDegrees(2.0f, 1.0f));  // clamped
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, lab::core::tiltDegrees(0.5f, 0.0f));   // no gravity
}

void test_rng_repeats_for_a_seed() {
  lab::core::Rng a(42);
  lab::core::Rng b(42);
  lab::core::Rng c(43);
  bool differs = false;
  for (int i = 0; i < 100; ++i) {
    const uint32_t value = a.next();
    TEST_ASSERT_EQUAL_UINT32(value, b.next());
    differs = differs || value != c.next();
  }
  TEST_ASSERT_TRUE(differs);
  lab::core::Rng zero(0);  // a zero seed must not lock the generator at zero
  TEST_ASSERT_TRUE(zero.next() != 0);
  for (int i = 0; i < 1000; ++i) {
    const float unit = a.unit();
    TEST_ASSERT_TRUE(unit >= 0.0f && unit < 1.0f);
    TEST_ASSERT_TRUE(a.below(7) < 7);
  }
}

// ---------------------------------------------------------------------------
// NoteSequencer
// ---------------------------------------------------------------------------

void test_note_sequencer_silent_when_empty() {
  lab::core::NoteSequencer sequencer;
  std::vector<int16_t> buffer(960, 123);
  sequencer.render(buffer.data(), buffer.size());
  for (int16_t sample : buffer) {
    TEST_ASSERT_EQUAL_INT16(0, sample);
  }
  TEST_ASSERT_TRUE(sequencer.idle());
}

void test_note_sequencer_output_is_bounded_and_audible() {
  lab::core::NoteSequencer sequencer;
  // Loudest possible cues on every wave, back to back.
  TEST_ASSERT_TRUE(sequencer.push({1320, 120, 1.0f, lab::core::Wave::Sine}));
  TEST_ASSERT_TRUE(sequencer.push({900, 120, 5.0f, lab::core::Wave::Square}));  // amp is clamped
  TEST_ASSERT_TRUE(sequencer.push({200, 120, 1.0f, lab::core::Wave::Noise}));
  TEST_ASSERT_FALSE(sequencer.idle());

  const size_t totalFrames = 16000 * 360 / 1000;
  std::vector<int16_t> all;
  std::vector<int16_t> block(240);
  double sumSquares = 0.0;
  while (all.size() < totalFrames + 480) {
    sequencer.render(block.data(), block.size());
    for (int16_t sample : block) {
      TEST_ASSERT_TRUE(std::abs(static_cast<int>(sample)) <= lab::core::kNotePeak);
      sumSquares += static_cast<double>(sample) * sample;
      all.push_back(sample);
    }
  }
  const double rms = std::sqrt(sumSquares / static_cast<double>(totalFrames));
  TEST_ASSERT_TRUE(rms > 2000.0);

  // Starts from zero (attack), and is silent again after the last note.
  TEST_ASSERT_EQUAL_INT16(0, all[0]);
  for (size_t i = totalFrames; i < all.size(); ++i) {
    TEST_ASSERT_EQUAL_INT16(0, all[i]);
  }
  TEST_ASSERT_TRUE(sequencer.idle());
}

void test_note_sequencer_envelope_has_no_click() {
  lab::core::NoteSequencer sequencer;
  sequencer.push({1000, 50, 1.0f, lab::core::Wave::Square});
  std::vector<int16_t> buffer(16000 * 50 / 1000 + 64);
  sequencer.render(buffer.data(), buffer.size());
  const size_t noteFrames = 16000 * 50 / 1000;
  // 4 ms attack and release at 16 kHz = 64 frames each: the edges ramp.
  TEST_ASSERT_TRUE(std::abs(static_cast<int>(buffer[1])) < 400);
  TEST_ASSERT_TRUE(std::abs(static_cast<int>(buffer[noteFrames - 1])) < 400);
  TEST_ASSERT_TRUE(std::abs(static_cast<int>(buffer[noteFrames / 2])) > 6000);
}

void test_note_sequencer_rest_and_queue_limit() {
  lab::core::NoteSequencer sequencer;
  size_t accepted = 0;
  for (size_t i = 0; i < lab::core::kNoteQueueSize + 8; ++i) {
    if (sequencer.push({0, 10, 0.0f, lab::core::Wave::Sine})) {
      ++accepted;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(lab::core::kNoteQueueSize - 1, accepted);  // full, the rest dropped

  std::vector<int16_t> buffer(16000);  // a second: far longer than 31 rests of 10 ms
  sequencer.render(buffer.data(), buffer.size());
  for (int16_t sample : buffer) {
    TEST_ASSERT_EQUAL_INT16(0, sample);
  }
  TEST_ASSERT_TRUE(sequencer.idle());
  TEST_ASSERT_TRUE(sequencer.push({880, 20, 0.5f, lab::core::Wave::Sine}));  // room again
}

void test_note_sequencer_clear_cuts_queue() {
  lab::core::NoteSequencer sequencer;
  sequencer.push({880, 1000, 1.0f, lab::core::Wave::Sine});
  sequencer.push({660, 1000, 1.0f, lab::core::Wave::Sine});
  std::vector<int16_t> block(240);
  sequencer.render(block.data(), block.size());
  sequencer.clear();
  TEST_ASSERT_FALSE(sequencer.idle());
  sequencer.render(block.data(), block.size());  // release tail (64 frames), then silence
  sequencer.render(block.data(), block.size());
  for (int16_t sample : block) {
    TEST_ASSERT_EQUAL_INT16(0, sample);
  }
  TEST_ASSERT_TRUE(sequencer.idle());
}

// idle() is what a caller polls to know its cue has finished (and then stops
// the audio engine), so it must stay false from the push until the last frame
// of the last note has been rendered, at every block boundary. The cross-task
// ordering behind this (render() raises "sounding" before it pops; idle() reads
// the ring before "sounding") cannot be raced in a single-threaded test.
void test_note_sequencer_idle_only_after_the_note_has_played() {
  lab::core::NoteSequencer sequencer;
  int16_t frame = 0;
  // Silent blocks first: the bug class is on the silent -> first note edge.
  for (int i = 0; i < 8; ++i) {
    sequencer.render(&frame, 1);
    TEST_ASSERT_TRUE(sequencer.idle());
  }

  const size_t noteFrames = 16000 * 5 / 1000;  // 5 ms = 80 frames
  TEST_ASSERT_TRUE(sequencer.push({880, 5, 1.0f, lab::core::Wave::Sine}));
  TEST_ASSERT_FALSE(sequencer.idle());  // queued, not yet popped
  for (size_t i = 0; i + 1 < noteFrames; ++i) {
    sequencer.render(&frame, 1);
    TEST_ASSERT_FALSE(sequencer.idle());  // popped and sounding
  }
  // A second note queued while the first is on its last frame keeps it busy.
  TEST_ASSERT_TRUE(sequencer.push({660, 5, 1.0f, lab::core::Wave::Sine}));
  for (size_t i = 0; i < noteFrames; ++i) {
    sequencer.render(&frame, 1);
    TEST_ASSERT_FALSE(sequencer.idle());
  }
  sequencer.render(&frame, 1);  // last frame of the second note
  TEST_ASSERT_TRUE(sequencer.idle());

  // A zero-length note makes no sound and does not leave the sequencer busy.
  TEST_ASSERT_TRUE(sequencer.push({880, 0, 1.0f, lab::core::Wave::Sine}));
  TEST_ASSERT_FALSE(sequencer.idle());
  sequencer.render(&frame, 1);
  TEST_ASSERT_EQUAL_INT16(0, frame);
  sequencer.render(&frame, 1);
  TEST_ASSERT_TRUE(sequencer.idle());

  // reset() (audio task stopped) returns to idle even mid-note.
  TEST_ASSERT_TRUE(sequencer.push({880, 100, 1.0f, lab::core::Wave::Sine}));
  sequencer.render(&frame, 1);
  TEST_ASSERT_FALSE(sequencer.idle());
  sequencer.reset();
  TEST_ASSERT_TRUE(sequencer.idle());
}

// ---------------------------------------------------------------------------
// ClockMath
// ---------------------------------------------------------------------------

void test_clock_bcd_round_trip() {
  for (uint8_t value = 0; value < 100; ++value) {
    TEST_ASSERT_EQUAL_UINT8(value, lab::core::bcdToBin(lab::core::binToBcd(value)));
  }
  TEST_ASSERT_EQUAL_HEX8(0x59, lab::core::binToBcd(59));
  TEST_ASSERT_EQUAL_UINT8(26, lab::core::bcdToBin(0x26));
}

void test_clock_epoch_round_trip() {
  struct Case {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    uint32_t epoch;
  };
  const Case cases[] = {
      {1970, 1, 1, 0, 0, 0, 0u},
      {2026, 1, 1, 0, 0, 0, 1767225600u},
      {2026, 12, 20, 14, 5, 9, 1797775509u},
      {2028, 2, 29, 23, 59, 59, 1835481599u},  // leap day
      {2099, 12, 31, 23, 59, 59, 4102444799u},
  };
  for (const Case &c : cases) {
    lab::core::DateTime value;
    value.year = c.year;
    value.month = c.month;
    value.day = c.day;
    value.hour = c.hour;
    value.minute = c.minute;
    value.second = c.second;
    TEST_ASSERT_EQUAL_UINT32(c.epoch, lab::core::toEpoch(value));

    const lab::core::DateTime back = lab::core::fromEpoch(c.epoch);
    TEST_ASSERT_EQUAL_UINT16(c.year, back.year);
    TEST_ASSERT_EQUAL_UINT8(c.month, back.month);
    TEST_ASSERT_EQUAL_UINT8(c.day, back.day);
    TEST_ASSERT_EQUAL_UINT8(c.hour, back.hour);
    TEST_ASSERT_EQUAL_UINT8(c.minute, back.minute);
    TEST_ASSERT_EQUAL_UINT8(c.second, back.second);
  }
  TEST_ASSERT_EQUAL_UINT32(lab::core::kClockMinValidEpoch, 1767225600u);
  TEST_ASSERT_EQUAL_UINT8(0, lab::core::fromEpoch(1797775509u).weekday);  // 2026-12-20: Sunday
  TEST_ASSERT_EQUAL_UINT8(4, lab::core::fromEpoch(0u).weekday);           // 1970-01-01: Thursday
}

void test_clock_rtc_round_trip() {
  const lab::core::DateTime original = lab::core::fromEpoch(1797775509u);
  uint8_t registers[lab::core::kRtcTimeRegisterCount] = {};
  TEST_ASSERT_TRUE(lab::core::encodeRtc(original, registers));
  TEST_ASSERT_EQUAL_HEX8(0x09, registers[0]);
  TEST_ASSERT_EQUAL_HEX8(0x05, registers[1]);
  TEST_ASSERT_EQUAL_HEX8(0x14, registers[2]);
  TEST_ASSERT_EQUAL_HEX8(0x20, registers[3]);
  TEST_ASSERT_EQUAL_HEX8(0x00, registers[4]);
  TEST_ASSERT_EQUAL_HEX8(0x12, registers[5]);
  TEST_ASSERT_EQUAL_HEX8(0x26, registers[6]);

  lab::core::DateTime decoded;
  TEST_ASSERT_TRUE(lab::core::decodeRtc(registers, decoded));
  TEST_ASSERT_EQUAL_UINT32(1797775509u, lab::core::toEpoch(decoded));

  // Unused high bits in the registers are ignored.
  registers[1] |= 0x80;
  registers[2] |= 0xC0;
  registers[3] |= 0xC0;
  registers[5] |= 0xE0;
  TEST_ASSERT_TRUE(lab::core::decodeRtc(registers, decoded));
  TEST_ASSERT_EQUAL_UINT32(1797775509u, lab::core::toEpoch(decoded));
}

void test_clock_rejects_lost_or_garbage_time() {
  uint8_t registers[lab::core::kRtcTimeRegisterCount] = {};
  lab::core::DateTime decoded;
  decoded.year = 1234;

  TEST_ASSERT_TRUE(lab::core::encodeRtc(lab::core::fromEpoch(1797775509u), registers));
  registers[0] |= lab::core::kRtcOscillatorStopBit;  // oscillator stopped: battery was flat
  TEST_ASSERT_FALSE(lab::core::decodeRtc(registers, decoded));
  TEST_ASSERT_EQUAL_UINT16(1234, decoded.year);  // output untouched on failure

  // Power-on default of the chip: 2000-01-01, oscillator flag clear after a
  // write of zeros. Year 2000 is before this firmware existed.
  const uint8_t powerOn[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x00};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(powerOn, decoded));

  const uint8_t year2025[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x12, 0x31, 0x03, 0x12, 0x25};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(year2025, decoded));
  const uint8_t year2026[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x26};
  TEST_ASSERT_TRUE(lab::core::decodeRtc(year2026, decoded));

  const uint8_t badBcd[lab::core::kRtcTimeRegisterCount] = {0x7A, 0x00, 0x00, 0x01, 0x04, 0x01, 0x26};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(badBcd, decoded));
  const uint8_t month13[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x00, 0x01, 0x04, 0x13, 0x26};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(month13, decoded));
  const uint8_t feb30[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x00, 0x30, 0x04, 0x02, 0x26};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(feb30, decoded));
  const uint8_t hour24[lab::core::kRtcTimeRegisterCount] = {0x00, 0x00, 0x24, 0x01, 0x04, 0x01, 0x26};
  TEST_ASSERT_FALSE(lab::core::decodeRtc(hour24, decoded));
  TEST_ASSERT_FALSE(lab::core::decodeRtc(nullptr, decoded));

  lab::core::DateTime tooLate = lab::core::fromEpoch(1797775509u);
  tooLate.year = 2100;
  TEST_ASSERT_FALSE(lab::core::encodeRtc(tooLate, registers));
}

void test_clock_day_numbers_across_year_boundary() {
  const uint32_t lastSecondOf2026 = 1798761599u;
  const uint32_t firstSecondOf2027 = 1798761600u;
  const int32_t lastDay = lab::core::localDayNumber(lastSecondOf2026, 0);
  TEST_ASSERT_EQUAL_INT32(lastDay + 1, lab::core::localDayNumber(firstSecondOf2027, 0));
  TEST_ASSERT_EQUAL_INT32(lastDay, lab::core::localDayNumber(firstSecondOf2027 - 86400u, 0));

  // 23:30 UTC on New Year's Eve is already tomorrow in UTC+1 and still today
  // in UTC-5.
  const uint32_t lateEvening = 1798759800u;
  TEST_ASSERT_EQUAL_INT32(lastDay, lab::core::localDayNumber(lateEvening, 0));
  TEST_ASSERT_EQUAL_INT32(lastDay + 1, lab::core::localDayNumber(lateEvening, 60));
  TEST_ASSERT_EQUAL_INT32(lastDay, lab::core::localDayNumber(lateEvening, -300));
  // 00:10 UTC on New Year's Day is still the old year in UTC-5.
  TEST_ASSERT_EQUAL_INT32(lastDay, lab::core::localDayNumber(firstSecondOf2027 + 600u, -300));

  // Every day of the following year advances by exactly one.
  for (uint32_t day = 0; day < 366; ++day) {
    TEST_ASSERT_EQUAL_INT32(lastDay + 1 + static_cast<int32_t>(day),
                            lab::core::localDayNumber(firstSecondOf2027 + day * 86400u, 0));
  }
  TEST_ASSERT_EQUAL_INT32(20807, lab::core::localDayNumber(1797775509u, 0));
}

void test_clock_format_local() {
  char buffer[24];
  TEST_ASSERT_EQUAL_UINT32(10, lab::core::formatLocal(1797775509u, 0, false, buffer, sizeof(buffer)));
  TEST_ASSERT_EQUAL_STRING("2026-12-20", buffer);
  lab::core::formatLocal(1797775509u, 60, true, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("2026-12-20 15:05", buffer);
  lab::core::formatLocal(1798759800u, 60, true, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("2027-01-01 00:30", buffer);

  char tiny[6];
  TEST_ASSERT_EQUAL_UINT32(5, lab::core::formatLocal(1797775509u, 0, false, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_STRING("2026-", tiny);  // truncated, still terminated
  TEST_ASSERT_EQUAL_UINT32(0, lab::core::formatLocal(1797775509u, 0, false, tiny, 0));
}

void test_clock_time_zone_row() {
  TEST_ASSERT_EQUAL_INT16(60, lab::core::nextTzOffsetMinutes(0));
  TEST_ASSERT_EQUAL_INT16(14 * 60, lab::core::nextTzOffsetMinutes(13 * 60));
  TEST_ASSERT_EQUAL_INT16(-12 * 60, lab::core::nextTzOffsetMinutes(14 * 60));  // wraps
  TEST_ASSERT_EQUAL_INT16(-11 * 60, lab::core::nextTzOffsetMinutes(-12 * 60));
  TEST_ASSERT_EQUAL_INT16(-12 * 60, lab::core::clampTzOffsetMinutes(-30000));
  TEST_ASSERT_EQUAL_INT16(14 * 60, lab::core::clampTzOffsetMinutes(30000));

  // 27 taps visit every whole hour once and return to the start.
  int16_t offset = 0;
  for (int i = 0; i < 27; ++i) {
    offset = lab::core::nextTzOffsetMinutes(offset);
    TEST_ASSERT_TRUE(offset >= lab::core::kTzMinMinutes && offset <= lab::core::kTzMaxMinutes);
  }
  TEST_ASSERT_EQUAL_INT16(0, offset);

  char buffer[12];
  lab::core::formatTzOffset(0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("UTC+0", buffer);
  lab::core::formatTzOffset(60, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("UTC+1", buffer);
  lab::core::formatTzOffset(-300, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("UTC-5", buffer);
  lab::core::formatTzOffset(330, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("UTC+5:30", buffer);
}

// ---------------------------------------------------------------------------
// TouchGesture
// ---------------------------------------------------------------------------

void test_touch_gesture_classification() {
  using lab::core::classifyRelease;
  TEST_ASSERT_TRUE(classifyRelease(0, 0, 80).isTap);
  TEST_ASSERT_TRUE(classifyRelease(26, -26, 80).isTap);       // inside tap slop
  TEST_ASSERT_FALSE(classifyRelease(27, 0, 80).isTap);
  TEST_ASSERT_TRUE(classifyRelease(0, 0, 5000).isTap);        // duration is reported, not judged

  // A setting-changing tap must also be quick: a resting thumb is not one.
  using lab::core::isDeliberateTap;
  TEST_ASSERT_TRUE(isDeliberateTap(classifyRelease(4, -3, 80)));
  TEST_ASSERT_TRUE(isDeliberateTap(classifyRelease(0, 0, lab::core::kGestureDeliberateTapMaxMs)));
  TEST_ASSERT_FALSE(isDeliberateTap(classifyRelease(0, 0, lab::core::kGestureDeliberateTapMaxMs + 1)));
  TEST_ASSERT_FALSE(isDeliberateTap(classifyRelease(0, 0, 5000)));  // long stationary grip
  TEST_ASSERT_FALSE(isDeliberateTap(classifyRelease(60, 0, 80)));   // a quick swipe is not a tap
  TEST_ASSERT_FALSE(isDeliberateTap(lab::core::TouchGesture{}));    // stray release

  TEST_ASSERT_TRUE(classifyRelease(3, 40, 200).isVSwipe);     // exactly the threshold
  TEST_ASSERT_TRUE(classifyRelease(-10, -90, 200).isVSwipe);
  TEST_ASSERT_FALSE(classifyRelease(3, 39, 200).isVSwipe);
  TEST_ASSERT_TRUE(classifyRelease(120, 20, 200).isHSwipe);
  TEST_ASSERT_TRUE(classifyRelease(-60, 5, 200).isHSwipe);

  // A diagonal drag is nothing: neither axis leads by the bias.
  const lab::core::TouchGesture diagonal = classifyRelease(60, 55, 200);
  TEST_ASSERT_FALSE(diagonal.isTap || diagonal.isHSwipe || diagonal.isVSwipe);
  // A drag between tap slop and swipe threshold is nothing either.
  const lab::core::TouchGesture shortDrag = classifyRelease(33, 2, 200);
  TEST_ASSERT_FALSE(shortDrag.isTap || shortDrag.isHSwipe || shortDrag.isVSwipe);

  // Never more than one kind at once.
  for (int dx = -100; dx <= 100; dx += 7) {
    for (int dy = -100; dy <= 100; dy += 7) {
      const lab::core::TouchGesture gesture = classifyRelease(dx, dy, 100);
      const int kinds = (gesture.isTap ? 1 : 0) + (gesture.isHSwipe ? 1 : 0) + (gesture.isVSwipe ? 1 : 0);
      TEST_ASSERT_TRUE(kinds <= 1);
      TEST_ASSERT_EQUAL_INT(dx, gesture.dx);
      TEST_ASSERT_EQUAL_INT(dy, gesture.dy);
    }
  }
}

void test_touch_tracker_lifecycle() {
  lab::core::TouchTracker tracker;
  TEST_ASSERT_FALSE(tracker.active());
  TEST_ASSERT_EQUAL_UINT32(0, tracker.heldMs(1000));
  // A release with no start is an empty gesture, not a tap.
  const lab::core::TouchGesture stray = tracker.release(10, 10, 1000);
  TEST_ASSERT_FALSE(stray.isTap || stray.isHSwipe || stray.isVSwipe);

  tracker.start(100, 80, 1000);
  TEST_ASSERT_TRUE(tracker.active());
  TEST_ASSERT_TRUE(tracker.stationary());
  TEST_ASSERT_EQUAL_UINT32(350, tracker.heldMs(1350));
  tracker.move(180, 84);
  TEST_ASSERT_FALSE(tracker.stationary());
  TEST_ASSERT_EQUAL_INT(80, tracker.dx());
  TEST_ASSERT_EQUAL_INT(4, tracker.dy());

  const lab::core::TouchGesture swipe = tracker.release(190, 85, 1400);
  TEST_ASSERT_TRUE(swipe.isHSwipe);
  TEST_ASSERT_EQUAL_INT(90, swipe.dx);
  TEST_ASSERT_EQUAL_UINT32(400, swipe.durationMs);
  TEST_ASSERT_FALSE(tracker.active());

  tracker.start(5, 5, 2000);
  tracker.cancel();
  TEST_ASSERT_FALSE(tracker.active());
  TEST_ASSERT_FALSE(tracker.release(5, 5, 2100).isTap);
}

// clear() then push() is how a mode plays fresh feedback over stale cues: the
// clear must drop only what was queued before it.
void test_note_sequencer_clear_keeps_notes_pushed_after_it() {
  lab::core::NoteSequencer sequencer;
  sequencer.push({880, 1000, 1.0f, lab::core::Wave::Sine});
  sequencer.push({660, 1000, 1.0f, lab::core::Wave::Sine});
  std::vector<int16_t> block(240);
  sequencer.render(block.data(), block.size());
  sequencer.clear();
  TEST_ASSERT_TRUE(sequencer.push({1319, 90, 1.0f, lab::core::Wave::Sine}));
  sequencer.render(block.data(), block.size());  // release tail of the old note, then the new one
  sequencer.render(block.data(), block.size());
  int peak = 0;
  for (int16_t sample : block) {
    peak = std::max(peak, std::abs(static_cast<int>(sample)));
  }
  TEST_ASSERT_TRUE(peak > 1000);
  TEST_ASSERT_FALSE(sequencer.idle());
  for (int i = 0; i < 8; ++i) {  // 90 ms = 1440 frames: done well within 8 blocks
    sequencer.render(block.data(), block.size());
  }
  TEST_ASSERT_TRUE(sequencer.idle());  // the 660 Hz note stayed dropped
}

void test_lab_format_seconds_and_durations() {
  char out[24];
  TEST_ASSERT_EQUAL_UINT32(4, lab::core::formatSeconds(41234, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("41.2", out);
  lab::core::formatSeconds(0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0.0", out);

  lab::core::formatDuration(0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0S", out);
  lab::core::formatDuration(59, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("59S", out);
  lab::core::formatDuration(60, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1M", out);
  lab::core::formatDuration(3 * 3600 + 59, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("3H", out);

  lab::core::formatAge(0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("NOW", out);
  lab::core::formatAge(59, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("NOW", out);
  lab::core::formatAge(60, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1M AGO", out);
  lab::core::formatAge(150, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("2M AGO", out);

  // Truncates into a small buffer and reports what it wrote.
  char tiny[3];
  TEST_ASSERT_EQUAL_UINT32(2, lab::core::formatAge(150, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_STRING("2M", tiny);
  TEST_ASSERT_EQUAL_UINT32(0, lab::core::formatAge(150, tiny, 0));
}

void test_lab_format_countdown_and_date() {
  char out[24];
  lab::core::formatCountdown(0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0:00", out);
  lab::core::formatCountdown(65, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1:05", out);
  lab::core::formatCountdown(3599, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("59:59", out);
  lab::core::formatCountdown(3600, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1H", out);

  const int32_t newYearsEve = lab::core::daysFromCivil(2026, 12, 31);
  TEST_ASSERT_EQUAL_UINT32(10, lab::core::formatDate(newYearsEve, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("2026-12-31", out);
  lab::core::formatDate(newYearsEve + 1, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("2027-01-01", out);
  lab::core::formatDate(lab::core::daysFromCivil(2026, 12, 20), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("2026-12-20", out);
}

void test_cue_palette_rules() {
  using lab::core::Cue;
  const Cue all[] = {Cue::Tick, Cue::Confirm, Cue::Refused, Cue::Chime, Cue::Urgent, Cue::Beat,
                     Cue::Go, Cue::Success, Cue::SuccessShort, Cue::Done, Cue::Error};
  for (Cue cue : all) {
    size_t count = 0;
    const lab::core::CueNote *notes = lab::core::cueNotes(cue, count);
    TEST_ASSERT_NOT_NULL(notes);
    TEST_ASSERT_TRUE(count > 0);
    TEST_ASSERT_TRUE(count < lab::core::kNoteQueueSize);  // fits the sequencer queue
    uint32_t total = 0;
    for (size_t i = 0; i < count; ++i) {
      total += notes[i].durMs;
      TEST_ASSERT_TRUE(notes[i].durMs > 0);
      if (notes[i].freqHz == 0) {
        continue;  // a rest
      }
      TEST_ASSERT_TRUE(notes[i].amp > 0.0f);
      TEST_ASSERT_TRUE(notes[i].amp <= 0.8f);
      if (notes[i].freqHz < lab::core::kCueSquareBelowHz) {
        TEST_ASSERT_TRUE(notes[i].wave == lab::core::Wave::Square);
      }
    }
    TEST_ASSERT_EQUAL_UINT32(total, lab::core::cueDurationMs(cue));
    TEST_ASSERT_TRUE(total <= 1000);
  }
  TEST_ASSERT_TRUE(lab::core::cueDurationMs(Cue::Confirm) <= 120);
  TEST_ASSERT_EQUAL_UINT32(240, lab::core::cueDurationMs(Cue::SuccessShort));
  TEST_ASSERT_EQUAL_UINT32(560, lab::core::cueDurationMs(Cue::Error));
  // The reader plays these through cueBlocking: each must fit its cap whole.
  for (Cue cue : {Cue::Tick, Cue::Confirm, Cue::Refused, Cue::Error}) {
    TEST_ASSERT_TRUE(lab::core::cueDurationMs(cue) <= lab::core::kBlockingCueMaxMs);
  }
}

void test_tap_guard() {
  lab::core::TapGuard guard;
  guard.screenChanged(1000);
  TEST_ASSERT_FALSE(guard.accepts(1000));
  TEST_ASSERT_FALSE(guard.accepts(1299));
  TEST_ASSERT_TRUE(guard.accepts(1300));
  // millis() wraps after 49.7 days.
  guard.screenChanged(0xFFFFFF00u);
  TEST_ASSERT_FALSE(guard.accepts(0xFFFFFF00u + 299u));
  TEST_ASSERT_FALSE(guard.accepts(43u));  // 299 ms after, across the wrap
  TEST_ASSERT_TRUE(guard.accepts(44u));   // 300 ms after
}

void test_tiny_text_checker() {
  static_assert(lab::core::tinyTextOk("BOOT FOR LAB LIST"), "accepted");
  static_assert(!lab::core::tinyTextOk("TODAY'S RUN"), "apostrophe banned");
  TEST_ASSERT_TRUE(lab::core::tinyTextOk("BOOT FOR LAB LIST"));
  TEST_ASSERT_TRUE(lab::core::tinyTextOk("RUN 41.2 S  BEST 39.8"));
  TEST_ASSERT_TRUE(lab::core::tinyTextOk("lower case is drawn as caps"));
  TEST_ASSERT_FALSE(lab::core::tinyTextOk("TODAY'S"));
  TEST_ASSERT_FALSE(lab::core::tinyTextOk("A = B"));
  TEST_ASSERT_FALSE(lab::core::tinyTextOk("BACK\\SLASH"));
  TEST_ASSERT_FALSE(lab::core::tinyTextOk(nullptr));
  const char fortyThree[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFG";
  const char fortyFour[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGH";
  TEST_ASSERT_EQUAL_UINT32(43, std::strlen(fortyThree));
  TEST_ASSERT_EQUAL_UINT32(44, std::strlen(fortyFour));
  TEST_ASSERT_TRUE(lab::core::tinyTextOk(fortyThree));
  TEST_ASSERT_FALSE(lab::core::tinyTextOk(fortyFour));
}

int main(int, char **) {
  UNITY_BEGIN();

  RUN_TEST(test_shake_rejects_set_down_bump);
  RUN_TEST(test_shake_rejects_tilt_reversal_with_lateral_noise);
  RUN_TEST(test_shake_rejects_duplicated_samples);
  RUN_TEST(test_shake_strict_rejects_walk_and_jog);
  RUN_TEST(test_shake_ignores_stillness_and_stale_stream);
  RUN_TEST(test_shake_quake_accepts_4_to_7_hz);
  RUN_TEST(test_shake_strict_accepts_5hz_2g);
  RUN_TEST(test_shake_tolerates_40ms_sample_holes);
  RUN_TEST(test_shake_refractory_blocks_retrigger);
  RUN_TEST(test_shake_accepts_oblique_axis);
  RUN_TEST(test_shake_suspect_flag);
  RUN_TEST(test_gravity_tracks_slow_tilt);

  RUN_TEST(test_long_axis_sign_for_both_orientations_and_flip);
  RUN_TEST(test_low_pass_uses_elapsed_time);
  RUN_TEST(test_tilt_degrees);
  RUN_TEST(test_rng_repeats_for_a_seed);

  RUN_TEST(test_note_sequencer_silent_when_empty);
  RUN_TEST(test_note_sequencer_output_is_bounded_and_audible);
  RUN_TEST(test_note_sequencer_envelope_has_no_click);
  RUN_TEST(test_note_sequencer_rest_and_queue_limit);
  RUN_TEST(test_note_sequencer_clear_cuts_queue);
  RUN_TEST(test_note_sequencer_idle_only_after_the_note_has_played);

  RUN_TEST(test_clock_bcd_round_trip);
  RUN_TEST(test_clock_epoch_round_trip);
  RUN_TEST(test_clock_rtc_round_trip);
  RUN_TEST(test_clock_rejects_lost_or_garbage_time);
  RUN_TEST(test_clock_day_numbers_across_year_boundary);
  RUN_TEST(test_clock_format_local);
  RUN_TEST(test_clock_time_zone_row);

  RUN_TEST(test_touch_gesture_classification);
  RUN_TEST(test_touch_tracker_lifecycle);

  RUN_TEST(test_note_sequencer_clear_keeps_notes_pushed_after_it);
  RUN_TEST(test_lab_format_seconds_and_durations);
  RUN_TEST(test_lab_format_countdown_and_date);
  RUN_TEST(test_cue_palette_rules);
  RUN_TEST(test_tap_guard);
  RUN_TEST(test_tiny_text_checker);

  return UNITY_END();
}
