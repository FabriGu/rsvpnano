#include "RainstickTestSupport.h"

// The synthesiser: level limits, silence, pitch, noise bed, thunder.

namespace rainstick_test {

namespace {

void test_materials_table() {
  TEST_ASSERT_EQUAL_STRING("CHIMES", kMaterials[0].name);
  TEST_ASSERT_EQUAL_STRING("RAIN", kMaterials[1].name);
  TEST_ASSERT_EQUAL_STRING("SEEDS", kMaterials[2].name);
  TEST_ASSERT_TRUE(kMaterials[0].pentatonic);
  TEST_ASSERT_TRUE(kMaterials[1].noiseExcite);
  for (const Material &material : kMaterials) {
    TEST_ASSERT_TRUE(material.fMinHz < material.fMaxHz);
    // Nothing above 5.5 kHz, jitter included.
    TEST_ASSERT_TRUE(material.fMaxHz * (material.pentatonic || material.noiseExcite ? 1.0f : 1.0f + kPitchJitter) <=
                     kMaxFreqHz);
    TEST_ASSERT_TRUE(material.decayMs > 0.0f && material.decayMs <= 400.0f);
  }
  for (float note : kPentatonicHz) {
    TEST_ASSERT_TRUE(note >= kMaterials[0].fMinHz && note <= kMaterials[0].fMaxHz);
  }
}

void test_synth_silent_when_empty() {
  RainSynth synth;
  TEST_ASSERT_TRUE(synth.idle());
  assertSilent(synth, kSynthSampleRateHz);
  TEST_ASSERT_TRUE(synth.idle());
}

void test_synth_level_bounded_and_audible() {
  for (uint8_t material = 0; material < kMaterialCount; ++material) {
    RainSynth synth;
    synth.reset(7 + material);
    synth.setMaterial(material);
    TEST_ASSERT_EQUAL_UINT8(material, synth.material());

    // 200 impacts per second for 3 s: three per 15 ms block.
    Level level;
    uint32_t n = 0;
    for (int block = 0; block < 200; ++block) {
      for (int i = 0; i < 3; ++i, ++n) {
        Impact impact;
        impact.xCell = static_cast<uint16_t>((n * 37u) % kCols);
        impact.energy = static_cast<uint8_t>(n % 5 == 0 ? 255 : 60 + (n * 13u) % 190);
        impact.kind = n % 6 == 0 ? ImpactKind::Pile : ImpactKind::Peg;
        TEST_ASSERT_TRUE(synth.push(impact));
      }
      renderInto(synth, kBlock, level);
    }
    char message[96];
    std::snprintf(message, sizeof(message), "%s: peak %d, RMS %.0f at 200 impacts/s", kMaterials[material].name,
                  level.peak, level.rms());
    TEST_MESSAGE(message);
    TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(kOutputPeakCounts, level.peak, "over 0.45 of full scale");
    TEST_ASSERT_TRUE_MESSAGE(level.rms() > 300.0, "too quiet to hear");

    // Nothing queued: gone within 400 ms, and then exactly zero.
    Level tail;
    renderInto(synth, kSynthSampleRateHz * 400 / 1000, tail);
    assertSilent(synth, kSynthSampleRateHz);
    TEST_ASSERT_TRUE(synth.idle());
  }
}

void test_synth_worst_case_stays_under_the_limit() {
  // Everything at once and far beyond what the sand can produce: the ring kept
  // full of full-energy hits, the noise bed pinned at its cap, thunder on top.
  for (uint8_t material = 0; material < kMaterialCount; ++material) {
    RainSynth synth;
    synth.reset(99);
    synth.setMaterial(material);
    Level level;
    for (int block = 0; block < 134; ++block) {  // 2 s
      Impact impact;
      impact.energy = 255;
      impact.xCell = static_cast<uint16_t>((block * 53) % kCols);
      while (synth.push(impact)) {
      }
      synth.addOverflow(1000);
      if (block % 27 == 0) {
        synth.thunder();
      }
      renderInto(synth, kBlock, level);
    }
    TEST_ASSERT_LESS_OR_EQUAL_INT(kOutputPeakCounts, level.peak);
    TEST_ASSERT_TRUE(level.rms() > 300.0);

    Level tail;
    renderInto(synth, kSynthSampleRateHz * 400 / 1000, tail);
    assertSilent(synth, kSynthSampleRateHz);
    TEST_ASSERT_TRUE(synth.idle());
  }
}

void test_synth_ring_reports_overflow() {
  RainSynth synth;
  Impact impact;
  impact.energy = 200;
  for (size_t i = 0; i < kImpactRingSize; ++i) {
    TEST_ASSERT_TRUE(synth.push(impact));
  }
  TEST_ASSERT_FALSE_MESSAGE(synth.push(impact), "a full ring must say so");
  TEST_ASSERT_FALSE(synth.idle());

  // The audio side drains it at no more than kMaxTriggersPerBlock per block.
  int16_t block[kBlock];
  synth.render(block, kBlock);
  int accepted = 0;
  while (synth.push(impact)) {
    ++accepted;
  }
  TEST_ASSERT_EQUAL_INT(kMaxTriggersPerBlock, accepted);
}

float pitchOf(uint8_t material, uint16_t xCell, ImpactKind kind) {
  RainSynth synth;
  synth.reset(3);
  synth.setMaterial(material);
  Impact impact;
  impact.xCell = xCell;
  impact.energy = 255;
  impact.kind = kind;
  synth.push(impact);
  Level level;
  std::vector<int16_t> samples;
  renderInto(synth, 800, level, &samples);  // 50 ms
  return dominantHz(samples, 640);
}

void test_chimes_play_a_scale_along_the_bar() {
  for (int note = 0; note < kPentatonicNotes; ++note) {
    const uint16_t xCell = static_cast<uint16_t>(note * kCols / kPentatonicNotes + kCols / 16);
    TEST_ASSERT_FLOAT_WITHIN(kPentatonicHz[note] * 0.03f, kPentatonicHz[note], pitchOf(0, xCell, ImpactKind::Peg));
  }
  TEST_ASSERT_FLOAT_WITHIN(40.0f, kPentatonicHz[0], pitchOf(0, 0, ImpactKind::Peg));
  TEST_ASSERT_FLOAT_WITHIN(80.0f, kPentatonicHz[7], pitchOf(0, kCols - 1, ImpactKind::Peg));
  // Out-of-range input is clamped, not indexed.
  TEST_ASSERT_FLOAT_WITHIN(80.0f, kPentatonicHz[7], pitchOf(0, 60000, ImpactKind::Peg));
  // Sand landing sounds an octave down.
  TEST_ASSERT_FLOAT_WITHIN(25.0f, kPentatonicHz[0] * kPilePitchRatio, pitchOf(0, 0, ImpactKind::Pile));
}

void test_single_voice_level_and_decay() {
  for (uint8_t material = 0; material < kMaterialCount; ++material) {
    RainSynth synth;
    synth.reset(11);
    synth.setMaterial(material);
    Impact impact;
    impact.xCell = 100;
    impact.energy = 255;
    TEST_ASSERT_TRUE(synth.push(impact));

    Level level;
    std::vector<int16_t> samples;
    renderInto(synth, 3200, level, &samples);  // 200 ms
    // One full hit is clearly audible (over 3 % of full scale) and far from the limit.
    TEST_ASSERT_GREATER_THAN_INT(1000, level.peak);
    TEST_ASSERT_LESS_THAN_INT(kOutputPeakCounts, level.peak);

    // Silent once decayMs (plus the excitation and one sample of slack) has passed.
    const size_t gone = static_cast<size_t>(kMaterials[material].decayMs * 16.0f) + kNoiseExciteSamples + 2;
    for (size_t i = gone; i < samples.size(); ++i) {
      TEST_ASSERT_EQUAL_INT16(0, samples[i]);
    }
    TEST_ASSERT_TRUE(synth.idle());
  }
}

void test_overflow_feeds_a_noise_bed() {
  RainSynth synth;
  synth.reset(5);
  Level rising;
  for (int block = 0; block < 20; ++block) {
    synth.addOverflow(100);
    renderInto(synth, kBlock, rising);
  }
  TEST_ASSERT_GREATER_THAN_INT(200, rising.peak);
  TEST_ASSERT_LESS_OR_EQUAL_INT(kOutputPeakCounts, rising.peak);
  // The bed is a bed: well under a single full hit.
  TEST_ASSERT_TRUE(rising.rms() < 3000.0);

  // Release: quieter straight away, exactly silent by kBedReleaseMs.
  Level releasing;
  renderInto(synth, static_cast<size_t>(kBedReleaseMs * 16.0f) + 1, releasing);
  TEST_ASSERT_TRUE(releasing.rms() < rising.rms());
  assertSilent(synth, 4000);
  TEST_ASSERT_TRUE(synth.idle());
}

void test_thunder() {
  RainSynth synth;
  synth.reset(21);
  synth.thunder();
  TEST_ASSERT_FALSE(synth.idle());
  Level burst;
  std::vector<int16_t> samples;
  renderInto(synth, static_cast<size_t>(kThunderMs * 16.0f), burst, &samples);
  char message[96];
  std::snprintf(message, sizeof(message), "thunder: peak %d, RMS %.0f, about %.0f Hz", burst.peak, burst.rms(),
                static_cast<double>(dominantHz(samples, samples.size())));
  TEST_MESSAGE(message);
  TEST_ASSERT_TRUE(burst.rms() > 1500.0);
  TEST_ASSERT_LESS_OR_EQUAL_INT(kOutputPeakCounts, burst.peak);
  // A low rumble around the resonator frequency.
  TEST_ASSERT_FLOAT_WITHIN(150.0f, kThunderHz, dominantHz(samples, samples.size()));
  assertSilent(synth, 8000);
  TEST_ASSERT_TRUE(synth.idle());
}

}  // namespace

void runSynthTests() {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_materials_table);
  RUN_TEST(test_synth_silent_when_empty);
  RUN_TEST(test_synth_level_bounded_and_audible);
  RUN_TEST(test_synth_worst_case_stays_under_the_limit);
  RUN_TEST(test_synth_ring_reports_overflow);
  RUN_TEST(test_chimes_play_a_scale_along_the_bar);
  RUN_TEST(test_single_voice_level_and_decay);
  RUN_TEST(test_overflow_feeds_a_noise_bed);
  RUN_TEST(test_thunder);
}

}  // namespace rainstick_test
