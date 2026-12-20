#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "lab/core/ClockMath.h"
#include "lab/core/ShakeDetector.h"
#include "lab/keepsake/core/CardLayout.h"
#include "lab/keepsake/core/Elapsed.h"
#include "lab/keepsake/core/KeepGestures.h"
#include "lab/keepsake/core/KeepGuard.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/keepsake/core/KeepsakeTuning.h"
#include "lab/keepsake/core/KnockDetector.h"
#include "lab/keepsake/core/ReturnPoint.h"
#include "lab/keepsake/core/SentencePicker.h"
#include "lab/keepsake/core/ShuffleBag.h"
#include "lab/keepsake/core/StorageText.h"
#include "text/LatinText.h"  // the reader's own table, to check ours against

// Host self-check for the Keepsakes core (see the pick spec and
// docs/lab/keepsake.md). Everything here runs the shipped constants from
// KeepsakeTuning.h, so retuning a threshold re-runs the walking, jogging and
// set-down cases against the new value.

using lab::core::ShakeDetector;
using namespace lab::keepsake;

namespace {

constexpr float kPi = 3.14159265f;
constexpr uint32_t kSampleMs = 8;  // MotionSensor::kSamplePeriodMs

// ---------------------------------------------------------------------------
// Motion helpers
// ---------------------------------------------------------------------------

uint32_t settleShake(ShakeDetector &detector, uint32_t fromMs, uint32_t durationMs) {
  uint32_t t = fromMs;
  for (; t < fromMs + durationMs; t += kSampleMs) {
    TEST_ASSERT_FALSE(detector.feed(0.0f, 0.0f, 1.0f, t));
  }
  return t;
}

// A sine of `amplitudeG` at `hz` on Y. `holeEveryMs` > 0 drops `holeMs` of
// samples per period, which is what a display flush does to the stream.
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

// Drives a KnockDetector with a bar lying flat, plus whatever the test adds.
struct KnockRig {
  KnockDetector detector;
  uint32_t t = 0;
  int fired = 0;
  uint32_t fireMs = 0;

  void feed(float ax, float ay, float az) {
    if (detector.feed(ax, ay, az, t)) {
      ++fired;
      fireMs = t;
    }
    t += kSampleMs;
  }
  void still(uint32_t durationMs) {
    for (uint32_t end = t + durationMs; t < end;) {
      feed(0.0f, 0.0f, 1.0f);
    }
  }
  // One knock: a sharp spike that rings out in three samples (24 ms).
  void knock(float amplitudeG = 1.2f) {
    feed(0.0f, 0.0f, 1.0f + amplitudeG);
    feed(0.0f, 0.0f, 1.0f - amplitudeG * 0.5f);
    feed(0.0f, 0.0f, 1.0f + amplitudeG * 0.2f);
  }
  // Two knocks `gapMs` apart (start to start), then quiet.
  void doubleKnock(uint32_t gapMs, float amplitudeG = 1.2f) {
    const uint32_t first = t;
    knock(amplitudeG);
    still(first + gapMs - t);
    knock(amplitudeG);
  }
  // A knock as the accelerometer's low-pass delivers it: the rise takes two
  // samples (0.30 g, then 0.90 g), and the ring-down dips under the quiet
  // level (0.05 g) and comes back (0.20 g) before it dies.
  void smearedKnock(float scale = 1.0f) {
    const float shape[] = {0.30f, 0.90f, -0.45f, 0.05f, -0.20f, 0.04f};
    for (float z : shape) {
      feed(0.0f, 0.0f, 1.0f + z * scale);
    }
  }
  void smearedDoubleKnock(uint32_t gapMs, float scale = 1.0f) {
    const uint32_t first = t;
    smearedKnock(scale);
    still(first + gapMs - t);
    smearedKnock(scale);
  }
};

// Drives KeepGestures the way the capture hook does: a reported gesture is
// confirmed (beep and redraw: kConfirmMs with no samples), then the bar has to
// come to rest before the next one counts.
struct GestureRig {
  static constexpr uint32_t kConfirmMs = 150;

  KeepGestures gestures;
  uint32_t t = 0;
  int shakes = 0;
  int knocks = 0;
  int suppressed = 0;
  uint32_t fireMs = 0;      // sample that completed the last gesture
  uint32_t windowMs = 0;    // when its swap window opened

  void feed(float ax, float ay, float az) {
    const KeepGesture gesture = gestures.feed(ax, ay, az, t, true);
    suppressed += gestures.suppressed() ? 1 : 0;
    if (gesture != KeepGesture::None) {
      shakes += gesture == KeepGesture::Shake ? 1 : 0;
      knocks += gesture == KeepGesture::Knock ? 1 : 0;
      fireMs = t;
      t += kConfirmMs;
      windowMs = t;
      gestures.onKeep(t);
    }
    t += kSampleMs;
  }
  void still(uint32_t durationMs) {
    for (uint32_t end = t + durationMs; t < end;) {
      feed(0.0f, 0.0f, 1.0f);
    }
  }
  void stillUntil(uint32_t untilMs) {
    while (t < untilMs) {
      feed(0.0f, 0.0f, 1.0f);
    }
  }
  // A 5 Hz, 2 g shake on Y. The hand keeps going through the confirmation.
  void shake(uint32_t durationMs) {
    const uint32_t start = t;
    while (t < start + durationMs) {
      feed(0.0f, 2.0f * std::sin(2.0f * kPi * 5.0f * static_cast<float>(t - start) / 1000.0f), 1.0f);
    }
  }
  void doubleKnock(uint32_t gapMs) {
    const uint32_t first = t;
    for (int knock = 0; knock < 2; ++knock) {
      feed(0.0f, 0.0f, 2.2f);
      feed(0.0f, 0.0f, 0.4f);
      feed(0.0f, 0.0f, 1.24f);
      if (knock == 0) {
        stillUntil(first + gapMs);
      }
    }
  }
};

// ---------------------------------------------------------------------------
// Text model for the sentence picker
// ---------------------------------------------------------------------------

struct Text {
  std::vector<bool> ends;  // ends[i]: word i ends a sentence
  size_t calls = 0;
  size_t minIndex = SIZE_MAX;
  size_t maxIndex = 0;

  // `sentences` sentences of `length` words each.
  static Text uniform(size_t sentences, size_t length) {
    Text text;
    text.ends.assign(sentences * length, false);
    for (size_t s = 0; s < sentences; ++s) {
      text.ends[s * length + length - 1] = true;
    }
    return text;
  }
  static Text unpunctuated(size_t words) {
    Text text;
    text.ends.assign(words, false);
    return text;
  }
};

bool textEnds(void *ctx, size_t index) {
  Text *text = static_cast<Text *>(ctx);
  ++text->calls;
  if (index < text->minIndex) {
    text->minIndex = index;
  }
  if (index > text->maxIndex) {
    text->maxIndex = index;
  }
  return index < text->ends.size() && text->ends[index];
}

// Plays words [first, last] at a steady pace starting at startMs.
void play(WordHistory &history, size_t first, size_t last, uint32_t startMs, uint32_t wordMs) {
  for (size_t index = first; index <= last; ++index) {
    history.record(startMs + static_cast<uint32_t>(index - first) * wordMs, index);
  }
}

KeepSpan pickPlaying(const WordHistory &history, Text &text, uint32_t onsetMs, size_t currentIndex) {
  PickRequest request;
  request.playing = true;
  request.onsetMs = onsetMs;
  request.currentIndex = currentIndex;
  request.wordCount = text.ends.size();
  return pickSentence(request, history, textEnds, &text);
}

// ---------------------------------------------------------------------------
// Card layout: a fixed-pitch "font", 10 px per character at 30 percent.
// ---------------------------------------------------------------------------

int measureFixed(void *ctx, const char *, size_t length, uint8_t scalePercent) {
  if (ctx != nullptr) {
    ++*static_cast<int *>(ctx);
  }
  return static_cast<int>(length) * 10 * scalePercent / 30;
}

std::string lineOf(const char *text, const CardLine &line) {
  return std::string(text + line.start, line.length);
}

std::string words(size_t count, const char *word = "word") {
  std::string text;
  for (size_t i = 0; i < count; ++i) {
    if (i > 0) {
      text += ' ';
    }
    text += word;
  }
  return text;
}

// LineReader callback: collects what it is handed.
struct Lines {
  std::vector<std::string> text;
  std::vector<uint32_t> offsets;
  size_t stopAfter = SIZE_MAX;
};

bool collectLine(void *ctx, uint32_t offset, const char *line, size_t length) {
  Lines *lines = static_cast<Lines *>(ctx);
  lines->text.emplace_back(line, length);
  lines->offsets.push_back(offset);
  return lines->text.size() < lines->stopAfter;
}

KeepRecord sampleRecord() {
  KeepRecord record;
  record.epoch = 1797768000u;  // 2026-12-20 12:00:00 UTC
  std::strcpy(record.bookPath, "/books/books/Middlemarch.rsvp");
  std::strcpy(record.title, "Middlemarch");
  std::strcpy(record.chapter, "Chapter 3");
  record.wordIndex = 12345;
  record.percent = 43;
  std::strcpy(record.text, "If we had a keen vision of all ordinary human life.");
  return record;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ===========================================================================
// Shake: the shipped configuration (kShake)
// ===========================================================================

void test_shake_config_is_the_spec() {
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.2f, kShake.peakG);
  TEST_ASSERT_EQUAL_UINT8(4, kShake.crossings);
  TEST_ASSERT_EQUAL_UINT16(50, kShake.minGapMs);
  TEST_ASSERT_EQUAL_UINT16(140, kShake.maxGapMs);
  TEST_ASSERT_EQUAL_UINT16(600, kShake.windowMs);
  TEST_ASSERT_EQUAL_UINT16(1500, kShake.refractoryMs);
  TEST_ASSERT_EQUAL_UINT16(500, kShake.gravityTauMs);
}

void test_shake_accepts_deliberate_5hz_shake() {
  ShakeDetector detector(kShake);
  const uint32_t t = settleShake(detector, 0, 1000);
  uint32_t firedMs = 0;
  TEST_ASSERT_EQUAL_INT(1, feedSine(detector, t, 1000, 5.0f, 2.0f, 0, 0, &firedMs));
  // The onset is the first crossing, well before the detection.
  TEST_ASSERT_TRUE(detector.onsetMs() >= t);
  TEST_ASSERT_TRUE(detector.onsetMs() + 150 <= firedMs);
  TEST_ASSERT_TRUE(firedMs - detector.onsetMs() <= kShake.windowMs);
}

void test_shake_accepts_4_to_6hz() {
  const float rates[] = {4.0f, 4.5f, 5.5f, 6.0f};
  for (float hz : rates) {
    ShakeDetector detector(kShake);
    const uint32_t t = settleShake(detector, 0, 1000);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(1, feedSine(detector, t, 1200, hz, 2.0f));
  }
}

void test_shake_rejects_walking_and_jogging() {
  struct Gait {
    float hz;
    float amplitudeG;
  };
  // The spec's two gaits, then the same rhythms far harder than a body moves:
  // they must fail on timing, not only on level.
  const Gait gaits[] = {{2.5f, 0.8f}, {3.0f, 1.5f}, {2.5f, 2.5f}, {3.0f, 3.0f}, {2.0f, 2.0f}};
  for (const Gait &gait : gaits) {
    ShakeDetector detector(kShake);
    const uint32_t t = settleShake(detector, 0, 1000);
    TEST_ASSERT_EQUAL_INT(0, feedSine(detector, t, 10000, gait.hz, gait.amplitudeG));
  }
}

void test_shake_rejects_set_down_bump() {
  const float amplitudes[] = {1.0f, 3.0f, 8.0f};
  for (float amplitude : amplitudes) {
    ShakeDetector detector(kShake);
    const uint32_t t = settleShake(detector, 0, 1000);
    for (uint32_t local = 0; local <= 40; local += 4) {  // a 40 ms half sine on Z
      const float bump = amplitude * std::sin(kPi * static_cast<float>(local) / 40.0f);
      TEST_ASSERT_FALSE(detector.feed(0.0f, 0.0f, 1.0f + bump, t + local));
    }
    settleShake(detector, t + 48, 2000);
  }
}

void test_shake_rejects_duplicated_sample_stream() {
  // One up-down knock where the sensor hands each value back several times.
  ShakeDetector detector(kShake);
  uint32_t t = settleShake(detector, 0, 1000);
  for (int repeat = 0; repeat < 6; ++repeat) {
    TEST_ASSERT_FALSE(detector.feed(0.0f, 2.5f, 1.0f, t));  // same timestamp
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
  settleShake(detector, t + kSampleMs, 2000);
}

void test_shake_tolerates_40ms_sample_holes() {
  // A display flush every 200 ms (300 wpm) and every 100 ms (600 wpm).
  const uint32_t periods[] = {200, 100};
  for (uint32_t period : periods) {
    ShakeDetector detector(kShake);
    const uint32_t t = settleShake(detector, 0, 1000);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(1, feedSine(detector, t, 1500, 5.0f, 2.0f, period, 40));
  }
}

void test_shake_refractory_blocks_an_immediate_second_fire() {
  ShakeDetector detector(kShake);
  const uint32_t t = settleShake(detector, 0, 1000);
  // 1.4 s of continuous shaking is one keep, not several.
  TEST_ASSERT_EQUAL_INT(1, feedSine(detector, t, 1400, 5.0f, 2.0f));
}

// ===========================================================================
// Double knock
// ===========================================================================

void test_knock_accepts_double_knock_on_a_still_bar() {
  const uint32_t gaps[] = {160, 250, 390};
  for (uint32_t gap : gaps) {
    KnockRig rig;
    rig.still(3000);
    const uint32_t firstKnockMs = rig.t;
    rig.doubleKnock(gap);
    rig.still(1000);
    TEST_ASSERT_EQUAL_INT(1, rig.fired);
    TEST_ASSERT_EQUAL_UINT32(firstKnockMs, rig.detector.onsetMs());
    // Recognised only once the quiet after the second knock has been seen.
    TEST_ASSERT_TRUE(rig.fireMs >= firstKnockMs + gap + kKnockQuietMs);
  }
}

void test_knock_rejects_single_knock() {
  KnockRig rig;
  rig.still(3000);
  rig.knock();
  rig.still(3000);
  TEST_ASSERT_EQUAL_INT(0, rig.fired);
}

void test_knock_rejects_triple_burst() {
  KnockRig rig;
  rig.still(3000);
  const uint32_t first = rig.t;
  rig.knock();
  rig.still(first + 200 - rig.t);
  rig.knock();
  rig.still(first + 400 - rig.t);
  rig.knock();
  rig.still(3000);
  TEST_ASSERT_EQUAL_INT(0, rig.fired);

  // And a drum roll of five.
  KnockRig roll;
  roll.still(3000);
  for (int i = 0; i < 5; ++i) {
    const uint32_t start = roll.t;
    roll.knock();
    roll.still(start + 180 - roll.t);
  }
  roll.still(3000);
  TEST_ASSERT_EQUAL_INT(0, roll.fired);
}

void test_knock_rejects_gap_outside_limits() {
  const uint32_t gaps[] = {80, 120, 480, 900};
  for (uint32_t gap : gaps) {
    KnockRig rig;
    rig.still(3000);
    rig.doubleKnock(gap);
    rig.still(600);  // short enough that a late second knock cannot pair with a third
    TEST_ASSERT_EQUAL_INT(0, rig.fired);
  }
}

void test_knock_rejects_a_shake() {
  KnockRig rig;
  rig.still(3000);
  const uint32_t start = rig.t;
  while (rig.t < start + 1500) {
    const float value = 2.0f * std::sin(2.0f * kPi * 5.0f * static_cast<float>(rig.t - start) / 1000.0f);
    rig.feed(0.0f, value, 1.0f);
  }
  rig.still(3000);
  TEST_ASSERT_EQUAL_INT(0, rig.fired);
}

void test_knock_rejects_set_down_bump_and_long_shove() {
  KnockRig rig;
  rig.still(3000);
  const uint32_t start = rig.t;
  while (rig.t <= start + 40) {  // 40 ms half sine, 3 g
    rig.feed(0.0f, 0.0f, 1.0f + 3.0f * std::sin(kPi * static_cast<float>(rig.t - start) / 40.0f));
  }
  rig.still(3000);
  TEST_ASSERT_EQUAL_INT(0, rig.fired);

  // Two shoves, each far longer than a knock rings.
  KnockRig shove;
  shove.still(3000);
  for (int i = 0; i < 2; ++i) {
    const uint32_t begin = shove.t;
    while (shove.t < begin + 120) {
      shove.feed(0.8f, 0.0f, 1.0f);
    }
    shove.still(130);
  }
  shove.still(2000);
  TEST_ASSERT_EQUAL_INT(0, shove.fired);
}

void test_knock_rejects_double_knock_while_the_bar_is_moving() {
  // Carried in a hand: the bar sways +/-20 degrees at 0.5 Hz while knocked.
  KnockRig rig;
  auto sway = [&](float extraZ) {
    const float angle = 20.0f * kPi / 180.0f * std::sin(2.0f * kPi * 0.5f * static_cast<float>(rig.t) / 1000.0f);
    rig.feed(std::sin(angle), 0.0f, std::cos(angle) + extraZ);
  };
  while (rig.t < 4000) {
    sway(0.0f);
  }
  for (int knock = 0; knock < 2; ++knock) {
    sway(1.2f);
    sway(-0.6f);
    sway(0.24f);
    const uint32_t until = rig.t + 226;
    while (rig.t < until) {
      sway(0.0f);
    }
  }
  while (rig.t < 8000) {
    sway(0.0f);
  }
  TEST_ASSERT_EQUAL_INT(0, rig.fired);
}

void test_knock_needs_two_seconds_of_stillness() {
  // Just set down in a new position: not yet "on a stand".
  KnockRig rig;
  rig.still(3000);
  for (uint32_t end = rig.t + 400; rig.t < end;) {  // turned onto its side
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  uint32_t settled = rig.t;
  while (rig.t < settled + 1000) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  TEST_ASSERT_FALSE(rig.detector.still());
  const uint32_t first = rig.t;
  rig.feed(1.0f, 0.0f, 1.2f);
  rig.feed(1.0f, 0.0f, -0.6f);
  while (rig.t < first + 250) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  rig.feed(1.0f, 0.0f, 1.2f);
  rig.feed(1.0f, 0.0f, -0.6f);
  while (rig.t < first + 1500) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  TEST_ASSERT_EQUAL_INT(0, rig.fired);

  // Left alone for long enough, the same knocks count.
  while (rig.t < first + 6000) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  TEST_ASSERT_TRUE(rig.detector.still());
  const uint32_t second = rig.t;
  rig.feed(1.0f, 0.0f, 1.2f);
  rig.feed(1.0f, 0.0f, -0.6f);
  while (rig.t < second + 250) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  rig.feed(1.0f, 0.0f, 1.2f);
  rig.feed(1.0f, 0.0f, -0.6f);
  while (rig.t < second + 1500) {
    rig.feed(1.0f, 0.0f, 0.0f);
  }
  TEST_ASSERT_EQUAL_INT(1, rig.fired);
}

void test_knock_refractory_and_stale_stream() {
  KnockRig rig;
  rig.still(3000);
  rig.doubleKnock(250);
  rig.still(300);
  TEST_ASSERT_EQUAL_INT(1, rig.fired);
  rig.doubleKnock(250);  // inside the refractory time
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(1, rig.fired);

  // The stream stops for two seconds: stillness has to be earned again.
  rig.still(3000);
  rig.t += 2000;
  rig.still(500);
  rig.doubleKnock(250);
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(1, rig.fired);
  rig.still(2500);
  rig.doubleKnock(250);
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(2, rig.fired);
}

void test_knock_survives_one_sample_hole() {
  // A 40 ms hole between the knocks (a display flush) must not hide the pair.
  KnockRig rig;
  rig.still(3000);
  const uint32_t first = rig.t;
  rig.knock();
  rig.still(80);
  rig.t += 40;  // nothing sampled
  rig.still(first + 250 - rig.t);
  rig.knock();
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(1, rig.fired);
}

void test_knock_accepts_a_rise_over_several_samples_and_a_ringing_decay() {
  // What the low-passed accelerometer really delivers. The old state machine
  // wanted quiet-to-peak between two samples and no dip while ringing down.
  const uint32_t gaps[] = {160, 250, 390};
  for (uint32_t gap : gaps) {
    KnockRig rig;
    rig.still(3000);
    const uint32_t firstKnockMs = rig.t;
    rig.smearedDoubleKnock(gap);
    rig.still(1000);
    TEST_ASSERT_EQUAL_INT(1, rig.fired);
    // The knock starts at its first sample above the quiet level, not its peak.
    TEST_ASSERT_EQUAL_UINT32(firstKnockMs, rig.detector.onsetMs());
    TEST_ASSERT_FALSE(rig.detector.inProgress());
  }

  // A 40 ms hole in the middle of the first knock's ring-down changes nothing.
  KnockRig holed;
  holed.still(3000);
  const uint32_t first = holed.t;
  holed.feed(0.0f, 0.0f, 1.30f);
  holed.feed(0.0f, 0.0f, 1.90f);
  holed.t += 40;
  holed.still(first + 250 - holed.t);
  holed.smearedKnock();
  holed.still(1000);
  TEST_ASSERT_EQUAL_INT(1, holed.fired);
}

void test_knock_rejects_soft_long_and_lone_smeared_knocks() {
  // Never reaches the peak level: a cup put down twice.
  KnockRig soft;
  soft.still(3000);
  soft.smearedDoubleKnock(250, 0.5f);  // peaks at 0.45 g
  soft.still(1000);
  TEST_ASSERT_EQUAL_INT(0, soft.fired);
  TEST_ASSERT_FALSE(soft.detector.inProgress());

  // One knock is still one knock, and while it waits for a partner the
  // detector says a pair may be forming.
  KnockRig lone;
  lone.still(3000);
  lone.smearedKnock();
  lone.still(100);
  TEST_ASSERT_TRUE(lone.detector.inProgress());
  lone.still(3000);
  TEST_ASSERT_EQUAL_INT(0, lone.fired);
  TEST_ASSERT_FALSE(lone.detector.inProgress());

  // Three of them.
  KnockRig triple;
  triple.still(3000);
  const uint32_t start = triple.t;
  triple.smearedKnock();
  triple.still(start + 200 - triple.t);
  triple.smearedKnock();
  triple.still(start + 400 - triple.t);
  triple.smearedKnock();
  triple.still(3000);
  TEST_ASSERT_EQUAL_INT(0, triple.fired);

  // Each "knock" rings for 120 ms: a wobbling stand, not a knock.
  KnockRig ringing;
  ringing.still(3000);
  for (int i = 0; i < 2; ++i) {
    const uint32_t begin = ringing.t;
    ringing.feed(0.0f, 0.0f, 1.9f);
    while (ringing.t < begin + 120) {
      ringing.feed(0.0f, 0.0f, (ringing.t / kSampleMs) % 2 == 0 ? 1.3f : 0.7f);
    }
    ringing.still(begin + 250 - ringing.t);
  }
  ringing.still(1000);
  TEST_ASSERT_EQUAL_INT(0, ringing.fired);

  // The first knock is real, the "second" only a soft tick: not a pair.
  KnockRig tick;
  tick.still(3000);
  const uint32_t tickStart = tick.t;
  tick.smearedKnock();
  tick.still(tickStart + 250 - tick.t);
  tick.feed(0.0f, 0.0f, 1.2f);
  tick.still(1000);
  TEST_ASSERT_EQUAL_INT(0, tick.fired);
}

void test_knock_clear_refractory_keeps_stillness() {
  KnockRig rig;
  rig.still(3000);
  rig.doubleKnock(250);
  rig.still(300);
  TEST_ASSERT_EQUAL_INT(1, rig.fired);
  rig.detector.clearRefractory();
  TEST_ASSERT_TRUE(rig.detector.still());  // no new two-second wait
  rig.still(300);                          // but quiet before the pair is still required
  rig.doubleKnock(250);
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(2, rig.fired);
}

// ===========================================================================
// Gestures: one long shake is one keep, and the correction is heard
// ===========================================================================

void test_gestures_second_shake_soon_after_the_first_is_heard() {
  // The reader sees the wrong sentence replay and shakes again within a
  // second. The detector's own 1.5 s dead time used to swallow that.
  const uint32_t delays[] = {800, 1200, 2000};
  for (uint32_t delayMs : delays) {
    GestureRig rig;
    rig.still(1000);
    rig.shake(700);
    TEST_ASSERT_EQUAL_INT(1, rig.shakes);
    const uint32_t firstMs = rig.fireMs;
    const uint32_t windowMs = rig.windowMs;
    rig.stillUntil(firstMs + delayMs);
    TEST_ASSERT_TRUE(rig.gestures.rested());
    rig.shake(700);
    rig.still(500);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, rig.shakes, "second shake not heard");
    // ... and inside the swap window, so it swaps instead of starting a new keep.
    TEST_ASSERT_FALSE(elapsed(rig.fireMs, windowMs, kSwapWindowMs));
    TEST_ASSERT_TRUE(rig.gestures.onsetMs() >= firstMs + delayMs);
  }
}

void test_gestures_one_long_shake_is_one_keep() {
  GestureRig rig;
  rig.still(1000);
  rig.shake(4000);  // long enough for the detector to re-arm twice
  rig.still(1000);
  TEST_ASSERT_EQUAL_INT(1, rig.shakes);
  TEST_ASSERT_GREATER_OR_EQUAL_INT(1, rig.suppressed);  // it did fire again, and was not counted

  // Stopping for less than kRestMs between two bursts is still one shake.
  GestureRig bursts;
  bursts.still(1000);
  bursts.shake(700);
  bursts.still(kRestMs - 100);
  bursts.shake(2500);
  bursts.still(1000);
  TEST_ASSERT_EQUAL_INT(1, bursts.shakes);
}

void test_gestures_swap_window_waits_for_a_shake_in_progress() {
  // Nothing going on: the window closes on time, measured from when it opened.
  TEST_ASSERT_FALSE(swapWindowClosed(5000 + kSwapWindowMs - 1, 5000, false));
  TEST_ASSERT_TRUE(swapWindowClosed(5000 + kSwapWindowMs, 5000, false));
  // Opened with a later stamp than the loop's clock (after the beep): not closed.
  TEST_ASSERT_FALSE(swapWindowClosed(5000, 5150, false));
  // A gesture forming holds it open, but not for ever.
  TEST_ASSERT_FALSE(swapWindowClosed(5000 + kSwapWindowMs + 100, 5000, true));
  TEST_ASSERT_TRUE(swapWindowClosed(5000 + kSwapWindowMs + kSwapGraceMs, 5000, true));

  // A second shake that begins just before the window ends completes after
  // it. The write is held back until the shake is recognised.
  GestureRig rig;
  rig.still(1000);
  rig.shake(700);
  TEST_ASSERT_EQUAL_INT(1, rig.shakes);
  const uint32_t windowMs = rig.windowMs;
  rig.stillUntil(windowMs + kSwapWindowMs - 150);
  const uint32_t start = rig.t;
  bool closedBeforeSecond = false;
  while (rig.shakes < 2 && rig.t < start + 1000) {
    closedBeforeSecond = closedBeforeSecond ||
                         swapWindowClosed(rig.t, windowMs, rig.gestures.inProgress(rig.t));
    rig.feed(0.0f, 2.0f * std::sin(2.0f * kPi * 5.0f * static_cast<float>(rig.t - start) / 1000.0f), 1.0f);
  }
  TEST_ASSERT_EQUAL_INT(2, rig.shakes);
  TEST_ASSERT_TRUE(elapsed(rig.fireMs, windowMs, kSwapWindowMs));  // it did finish late
  TEST_ASSERT_FALSE(closedBeforeSecond);

  // With nobody shaking, nothing is "in progress" and nothing holds the write.
  GestureRig idle;
  idle.still(1000);
  idle.shake(700);
  idle.still(kSwapWindowMs);
  TEST_ASSERT_FALSE(idle.gestures.inProgress(idle.t));
}

void test_gestures_second_double_knock_is_heard() {
  GestureRig rig;
  rig.still(3000);
  rig.doubleKnock(250);
  rig.still(400);
  TEST_ASSERT_EQUAL_INT(1, rig.knocks);
  TEST_ASSERT_EQUAL_INT(0, rig.shakes);
  const uint32_t firstMs = rig.fireMs;
  const uint32_t windowMs = rig.windowMs;
  rig.stillUntil(firstMs + 900);
  rig.doubleKnock(250);
  rig.still(600);
  TEST_ASSERT_EQUAL_INT(2, rig.knocks);
  TEST_ASSERT_FALSE(elapsed(rig.fireMs, windowMs, kSwapWindowMs));

  // Knock switched off: the pair is seen but not reported.
  KeepGestures off;
  uint32_t t = 0;
  int reported = 0;
  auto feed = [&](float z) {
    reported += off.feed(0.0f, 0.0f, z, t, false) != KeepGesture::None ? 1 : 0;
    t += kSampleMs;
  };
  while (t < 3000) {
    feed(1.0f);
  }
  for (int knock = 0; knock < 2; ++knock) {
    feed(2.2f);
    feed(0.4f);
    feed(1.24f);
    for (int i = 0; i < 28; ++i) {
      feed(1.0f);
    }
  }
  while (t < 5000) {
    feed(1.0f);
  }
  TEST_ASSERT_EQUAL_INT(0, reported);
}

void test_elapsed_reads_a_later_stamp_as_not_yet() {
  TEST_ASSERT_FALSE(elapsed(1000, 1000, kCardMessageMs));
  TEST_ASSERT_FALSE(elapsed(1000 + kCardMessageMs - 1, 1000, kCardMessageMs));
  TEST_ASSERT_TRUE(elapsed(1000 + kCardMessageMs, 1000, kCardMessageMs));
  // The deck stamps a message with millis() while handling a touch; update()
  // then compares it with the time read at the top of that same loop, which is
  // earlier. A plain unsigned subtraction wraps and reads as "long ago".
  TEST_ASSERT_TRUE(static_cast<uint32_t>(1000u - 1035u) >= kCardMessageMs);  // the old test
  TEST_ASSERT_FALSE(elapsed(1000, 1001, kCardMessageMs));
  TEST_ASSERT_FALSE(elapsed(1000, 1035, kCardMessageMs));
  TEST_ASSERT_FALSE(elapsed(1000, 4000, kCardMessageMs));  // a book load took three seconds
  TEST_ASSERT_FALSE(elapsed(1035 + kCardMessageMs - 1, 1035, kCardMessageMs));
  TEST_ASSERT_TRUE(elapsed(1035 + kCardMessageMs, 1035, kCardMessageMs));
  // Across the 49-day millis() wrap.
  TEST_ASSERT_FALSE(elapsed(100, 0xFFFFFF00u, kCardMessageMs));
  TEST_ASSERT_TRUE(elapsed(kCardMessageMs, 0xFFFFFF00u, kCardMessageMs));
}

// ===========================================================================
// Sentence picker
// ===========================================================================

void test_history_word_at_time() {
  WordHistory history;
  size_t index = 99;
  TEST_ASSERT_FALSE(history.wordAt(1000, index));

  play(history, 10, 20, 1000, 200);
  TEST_ASSERT_TRUE(history.wordAt(1000, index));
  TEST_ASSERT_EQUAL_UINT32(10, index);
  TEST_ASSERT_TRUE(history.wordAt(1399, index));
  TEST_ASSERT_EQUAL_UINT32(11, index);
  TEST_ASSERT_TRUE(history.wordAt(9000, index));  // after everything: the newest
  TEST_ASSERT_EQUAL_UINT32(20, index);
  TEST_ASSERT_TRUE(history.wordAt(500, index));   // before everything: the oldest
  TEST_ASSERT_EQUAL_UINT32(10, index);

  // Repeats of the word on screen do not use up the ring.
  const size_t before = history.size();
  history.record(5000, 20);
  history.record(5008, 20);
  TEST_ASSERT_EQUAL_UINT32(before, history.size());
}

void test_history_keeps_the_last_32_and_survives_millis_wrap() {
  WordHistory history;
  const uint32_t start = 0xFFFFFFFFu - 2000u;  // wraps part way through
  play(history, 0, 49, start, 100);
  TEST_ASSERT_EQUAL_UINT32(kWordHistorySize, history.size());
  size_t index = 0;
  TEST_ASSERT_TRUE(history.wordAt(start + 4950, index));
  TEST_ASSERT_EQUAL_UINT32(49, index);
  TEST_ASSERT_TRUE(history.wordAt(start + 3050, index));  // after the wrap
  TEST_ASSERT_EQUAL_UINT32(30, index);
  TEST_ASSERT_TRUE(history.wordAt(start, index));  // older than the ring: the oldest kept
  TEST_ASSERT_EQUAL_UINT32(18, index);
}

void test_pick_paused_keeps_the_sentence_around_the_current_word() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  PickRequest request;
  request.playing = false;
  request.currentIndex = 15;
  request.wordCount = text.ends.size();
  KeepSpan span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_TRUE(span.valid);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_EQUAL_UINT32(19, span.end);
  TEST_ASSERT_FALSE(span.trimmedStart);
  TEST_ASSERT_FALSE(span.trimmedEnd);
  TEST_ASSERT_FALSE(span.usedPrevious);

  // Paused on the first word of a sentence: no reaction time to allow for.
  request.currentIndex = 20;
  span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(20, span.start);
  TEST_ASSERT_EQUAL_UINT32(29, span.end);
  TEST_ASSERT_FALSE(span.usedPrevious);

  // First and last words of the book.
  request.currentIndex = 0;
  span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(0, span.start);
  TEST_ASSERT_EQUAL_UINT32(9, span.end);
  request.currentIndex = 99;
  span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(90, span.start);
  TEST_ASSERT_EQUAL_UINT32(99, span.end);
  request.currentIndex = 5000;  // out of range: clamped, never read past the end
  span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(99, span.end);
}

void test_pick_playing_mid_sentence_keeps_that_sentence() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 30, 0, 200);  // 300 wpm
  // Word 16 is on screen from 3200 to 3399. Shake begins 350 ms after 3300.
  const KeepSpan span = pickPlaying(history, text, 3300 + kKeepReactionMs, 19);
  TEST_ASSERT_TRUE(span.valid);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_EQUAL_UINT32(19, span.end);
  TEST_ASSERT_FALSE(span.usedPrevious);
}

void test_pick_playing_in_first_three_words_keeps_previous() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 30, 0, 200);
  // Anchor words 10, 11 and 12 are the first three of their sentence.
  for (size_t word = 10; word <= 12; ++word) {
    const uint32_t anchorMs = static_cast<uint32_t>(word) * 200 + 100;
    const KeepSpan span = pickPlaying(history, text, anchorMs + kKeepReactionMs, word + 2);
    TEST_ASSERT_TRUE(span.usedPrevious);
    TEST_ASSERT_EQUAL_UINT32(0, span.start);
    TEST_ASSERT_EQUAL_UINT32(9, span.end);
  }
  // Word 13 is the fourth, and 700 ms in: this sentence.
  const KeepSpan span = pickPlaying(history, text, 13 * 200 + 100 + kKeepReactionMs, 15);
  TEST_ASSERT_FALSE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
}

void test_pick_first_sentence_has_no_previous() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 30, 0, 200);
  const KeepSpan span = pickPlaying(history, text, 200 + kKeepReactionMs, 3);  // anchor: word 1
  TEST_ASSERT_TRUE(span.valid);
  TEST_ASSERT_FALSE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(0, span.start);
  TEST_ASSERT_EQUAL_UINT32(9, span.end);
}

void test_pick_anchor_is_onset_minus_350ms_at_300wpm() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 40, 0, 200);
  // Onset at 4050: the reader is on word 20 (the next sentence) by then, but
  // 350 ms earlier word 18 was showing. The sentence that just landed is kept.
  KeepSpan span = pickPlaying(history, text, 4050, 21);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_EQUAL_UINT32(19, span.end);
  TEST_ASSERT_FALSE(span.usedPrevious);
  // A slower hand: onset at 4500 -> anchor 4150 -> word 20, the first word of
  // the new sentence. Still the sentence that just landed.
  span = pickPlaying(history, text, 4500, 23);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_TRUE(span.usedPrevious);
}

void test_pick_anchor_and_time_rule_at_600wpm() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 31, 0, 100);  // 600 wpm: a 10-word sentence lasts 1 s
  // Onset 2000 -> anchor 1650 -> word 16, 650 ms into its sentence: kept.
  KeepSpan span = pickPlaying(history, text, 2000, 20);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_EQUAL_UINT32(19, span.end);
  TEST_ASSERT_FALSE(span.usedPrevious);
  // Onset 1850 -> anchor 1500 -> word 15. Past the first three words, but the
  // sentence has only been up for 500 ms: the previous one is meant.
  span = pickPlaying(history, text, 1850, 18);
  TEST_ASSERT_TRUE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(0, span.start);
  TEST_ASSERT_EQUAL_UINT32(9, span.end);
  // Exactly 600 ms in is no longer "just started".
  span = pickPlaying(history, text, 1600 + kKeepReactionMs, 19);
  TEST_ASSERT_FALSE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
}

void test_pick_time_rule_uses_the_current_pass_after_a_replay() {
  Text text = Text::uniform(10, 10);
  WordHistory history;
  play(history, 0, 18, 0, 200);       // read up to word 18 ...
  play(history, 10, 16, 3800, 200);   // ... then the keep replays the sentence from word 10
  // Anchor at 4900 -> word 15 of the replay, which began at 3800 (1100 ms ago).
  uint32_t startedMs = 0;
  TEST_ASSERT_TRUE(history.runStartMs(4900, 10, 15, startedMs));
  TEST_ASSERT_EQUAL_UINT32(3800, startedMs);
  const KeepSpan span = pickPlaying(history, text, 4900 + kKeepReactionMs, 16);
  TEST_ASSERT_FALSE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
}

void test_pick_time_rule_is_skipped_when_the_start_is_not_remembered() {
  Text text = Text::uniform(2, 60);  // two 60-word sentences
  WordHistory history;
  play(history, 0, 110, 0, 100);     // the ring only reaches back 32 words
  uint32_t startedMs = 0;
  TEST_ASSERT_FALSE(history.runStartMs(10000, 60, 100, startedMs));
  const KeepSpan span = pickPlaying(history, text, 10000 + kKeepReactionMs, 105);
  TEST_ASSERT_FALSE(span.usedPrevious);
  TEST_ASSERT_EQUAL_UINT32(60, span.start);
  TEST_ASSERT_EQUAL_UINT32(119, span.end);
}

void test_pick_scan_is_bounded_on_text_without_punctuation() {
  Text text = Text::unpunctuated(10000);
  const KeepSpan span = sentenceAround(5000, text.ends.size(), textEnds, &text);
  TEST_ASSERT_TRUE(span.valid);
  // Never more than 80 words examined each way.
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(2 * kMaxSentenceScanWords, text.calls);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(5000 - kMaxSentenceScanWords, text.minIndex);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(5000 + kMaxSentenceScanWords, text.maxIndex);
  // And what is kept is 40 + 40 around the anchor, marked as cut at both ends.
  TEST_ASSERT_EQUAL_UINT32(5000 - kTrimWordsEachSide, span.start);
  TEST_ASSERT_EQUAL_UINT32(5000 + kTrimWordsEachSide, span.end);
  TEST_ASSERT_TRUE(span.trimmedStart);
  TEST_ASSERT_TRUE(span.trimmedEnd);

  // The whole pick, playing, is bounded too: the new-sentence rule cannot
  // start a second scan when the sentence start is unknown.
  text.calls = 0;
  WordHistory history;
  play(history, 4990, 5010, 0, 100);
  const KeepSpan picked = pickPlaying(history, text, 1500, 5010);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(2 * kMaxSentenceScanWords, text.calls);
  TEST_ASSERT_FALSE(picked.usedPrevious);
}

void test_pick_trims_overlong_sentences_around_the_anchor() {
  // One 200-word sentence, words 100..299.
  Text text = Text::unpunctuated(400);
  text.ends[99] = true;
  text.ends[299] = true;

  KeepSpan span = sentenceAround(180, text.ends.size(), textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(140, span.start);
  TEST_ASSERT_EQUAL_UINT32(220, span.end);
  TEST_ASSERT_TRUE(span.trimmedStart);
  TEST_ASSERT_TRUE(span.trimmedEnd);

  // Anchor near the start: the real start is kept, only the end is cut.
  span = sentenceAround(110, text.ends.size(), textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(100, span.start);
  TEST_ASSERT_EQUAL_UINT32(150, span.end);
  TEST_ASSERT_FALSE(span.trimmedStart);
  TEST_ASSERT_TRUE(span.trimmedEnd);

  // Anchor near the end: the mirror image.
  span = sentenceAround(290, text.ends.size(), textEnds, &text);
  TEST_ASSERT_EQUAL_UINT32(250, span.start);
  TEST_ASSERT_EQUAL_UINT32(299, span.end);
  TEST_ASSERT_TRUE(span.trimmedStart);
  TEST_ASSERT_FALSE(span.trimmedEnd);

  // An 80-word sentence is not trimmed at all.
  Text eighty = Text::uniform(3, 80);
  span = sentenceAround(120, eighty.ends.size(), textEnds, &eighty);
  TEST_ASSERT_EQUAL_UINT32(80, span.start);
  TEST_ASSERT_EQUAL_UINT32(159, span.end);
  TEST_ASSERT_FALSE(span.trimmedStart);
  TEST_ASSERT_FALSE(span.trimmedEnd);
}

void test_pick_gesture_after_lifting_the_thumb_follows_playback() {
  uint32_t onset = 10000;
  TEST_ASSERT_TRUE(gestureFollowsPlayback(true, true, 10400, false, onset));
  TEST_ASSERT_EQUAL_UINT32(10000, onset);  // playing: the shake's own onset

  // Never played on this visit to the reader: the word on screen is meant.
  TEST_ASSERT_FALSE(gestureFollowsPlayback(false, false, 0, false, onset));

  // Thumb lifted 400 ms before the shake began: lifting was the reaction.
  TEST_ASSERT_TRUE(gestureFollowsPlayback(false, true, 9600, false, onset));
  TEST_ASSERT_EQUAL_UINT32(9600, onset);

  // Playback stopped after the shake had begun (the thumb slipped): unchanged.
  onset = 10000;
  TEST_ASSERT_TRUE(gestureFollowsPlayback(false, true, 10100, false, onset));
  TEST_ASSERT_EQUAL_UINT32(10000, onset);

  // Paused for a second or more: a deliberate "this one".
  TEST_ASSERT_FALSE(gestureFollowsPlayback(false, true, 10000 - kPauseToGestureMs, false, onset));
  TEST_ASSERT_TRUE(gestureFollowsPlayback(false, true, 10001 - kPauseToGestureMs, false, onset));
  onset = 10000;

  // "Pause mode: Sentence" parks the reader on a sentence's last word: that
  // sentence is on screen and is the one meant.
  TEST_ASSERT_FALSE(gestureFollowsPlayback(false, true, 9800, true, onset));
  TEST_ASSERT_EQUAL_UINT32(10000, onset);

  // End to end at 400 wpm (150 ms a word), sentences of 8 words. The reader
  // finishes sentence 0, the thumb comes up two words into sentence 1 and the
  // shake starts 400 ms later.
  Text text = Text::uniform(4, 8);
  WordHistory history;
  play(history, 0, 9, 1000, 150);
  const uint32_t stoppedMs = 1000 + 9 * 150 + 50;
  PickRequest request;
  request.currentIndex = 9;
  request.wordCount = text.ends.size();
  request.onsetMs = stoppedMs + 400;
  // The old rule: paused, so the sentence around the current word. Wrong one.
  request.playing = false;
  TEST_ASSERT_EQUAL_UINT32(8, pickSentence(request, history, textEnds, &text).start);
  // The new rule.
  request.playing = gestureFollowsPlayback(false, true, stoppedMs, false, request.onsetMs);
  TEST_ASSERT_TRUE(request.playing);
  const KeepSpan span = pickSentence(request, history, textEnds, &text);
  TEST_ASSERT_TRUE(span.valid);
  TEST_ASSERT_EQUAL_UINT32(0, span.start);
  TEST_ASSERT_EQUAL_UINT32(7, span.end);
}

void test_sentence_before_is_the_swap_target() {
  Text text = Text::uniform(10, 10);
  KeepSpan span = sentenceBefore(20, text.ends.size(), textEnds, &text);
  TEST_ASSERT_TRUE(span.valid);
  TEST_ASSERT_EQUAL_UINT32(10, span.start);
  TEST_ASSERT_EQUAL_UINT32(19, span.end);
  span = sentenceBefore(0, text.ends.size(), textEnds, &text);
  TEST_ASSERT_FALSE(span.valid);  // "NO EARLIER SENTENCE"

  Text empty;
  TEST_ASSERT_FALSE(sentenceAround(0, 0, textEnds, &empty).valid);
}

// ===========================================================================
// Guard: arming, burst, duplicates
// ===========================================================================

void test_guard_arming() {
  TEST_ASSERT_TRUE(KeepGuard::armed(true, true, 3600000));        // playing: always
  TEST_ASSERT_TRUE(KeepGuard::armed(true, false, 0));
  TEST_ASSERT_TRUE(KeepGuard::armed(true, false, kPausedArmMs - 1));
  TEST_ASSERT_FALSE(KeepGuard::armed(true, false, kPausedArmMs));  // paused in a bag
  TEST_ASSERT_FALSE(KeepGuard::armed(true, false, 3600000));
  TEST_ASSERT_FALSE(KeepGuard::armed(false, true, 0));             // switched off
  TEST_ASSERT_FALSE(KeepGuard::armed(false, false, 0));
  TEST_ASSERT_EQUAL_UINT32(10000, kPausedArmMs);
}

void test_guard_fourth_keep_inside_a_minute_is_dropped() {
  KeepGuard guard;
  const uint32_t book = bookIdFor("/books/books/a.rsvp");
  const uint32_t times[] = {1000, 11000, 21000};
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, static_cast<uint32_t>(i * 10), times[i]));
    guard.record(book, static_cast<uint32_t>(i * 10), times[i]);
  }
  TEST_ASSERT_EQUAL(KeepVerdict::Burst, guard.check(book, 500, 31000));
  // ... and further ones for a minute from then, even after the first three
  // keeps have aged out of the window.
  TEST_ASSERT_TRUE(guard.lockedOut(31001));
  TEST_ASSERT_EQUAL(KeepVerdict::Burst, guard.check(book, 500, 62000));
  TEST_ASSERT_EQUAL(KeepVerdict::Burst, guard.check(book, 500, 90999));
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 500, 91000));
}

void test_guard_three_keeps_spread_out_are_fine() {
  KeepGuard guard;
  const uint32_t book = bookIdFor("/books/books/a.rsvp");
  for (uint32_t i = 0; i < 12; ++i) {
    const uint32_t nowMs = 1000 + i * 25000;  // one every 25 s: at most 3 per minute
    TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, i * 10, nowMs));
    guard.record(book, i * 10, nowMs);
  }
}

void test_guard_duplicate_is_dropped() {
  KeepGuard guard;
  const uint32_t book = bookIdFor("/books/books/a.rsvp");
  const uint32_t other = bookIdFor("/books/books/b.rsvp");
  TEST_ASSERT_NOT_EQUAL(book, other);
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 120, 1000));
  guard.record(book, 120, 1000);
  TEST_ASSERT_EQUAL(KeepVerdict::Duplicate, guard.check(book, 120, 5000));
  TEST_ASSERT_EQUAL(KeepVerdict::Duplicate, guard.check(book, 120, 500000));  // not time limited
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 121, 5000));       // another sentence
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(other, 120, 5000));      // another book
  // A duplicate is reported as such even while a burst lockout would apply later.
  guard.record(book, 130, 6000);
  guard.record(book, 140, 7000);
  TEST_ASSERT_EQUAL(KeepVerdict::Duplicate, guard.check(book, 130, 8000));
  TEST_ASSERT_FALSE(guard.lockedOut(8000));  // a duplicate does not start a lockout
}

void test_guard_swap_replaces_without_counting_as_a_keep() {
  KeepGuard guard;
  const uint32_t book = bookIdFor("/x");
  guard.record(book, 100, 1000);
  guard.record(book, 200, 2000);
  // The second keep is swapped to the sentence before it.
  TEST_ASSERT_FALSE(guard.matchesEarlier(book, 190));
  guard.replaceLast(book, 190);
  TEST_ASSERT_EQUAL(KeepVerdict::Duplicate, guard.check(book, 190, 3000));
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 200, 3000));  // 200 was never kept
  // Still only two keeps: a third is allowed.
  guard.record(book, 300, 3000);
  TEST_ASSERT_EQUAL(KeepVerdict::Burst, guard.check(book, 400, 4000));

  // A swap that lands on a sentence already kept: the held keep is forgotten.
  KeepGuard second;
  second.record(book, 100, 1000);
  second.record(book, 110, 2000);
  TEST_ASSERT_TRUE(second.matchesEarlier(book, 100));
  TEST_ASSERT_FALSE(second.matchesEarlier(book, 110));  // the newest does not match itself
  second.forgetLast();
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, second.check(book, 110, 3000));
  TEST_ASSERT_EQUAL(KeepVerdict::Duplicate, second.check(book, 100, 3000));
  second.record(book, 120, 3000);
  second.record(book, 130, 4000);
  TEST_ASSERT_EQUAL(KeepVerdict::Burst, second.check(book, 140, 5000));  // 3 real keeps
}

void test_guard_failed_write_can_be_retried() {
  KeepGuard guard;
  const uint32_t book = bookIdFor("/x");
  guard.record(book, 100, 1000);
  guard.forgetLast();  // the card refused it
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 100, 2000));
  guard.forgetLast();  // nothing left: must not underflow
  guard.replaceLast(book, 5);
  TEST_ASSERT_EQUAL(KeepVerdict::Accept, guard.check(book, 5, 2000));
}

void test_rest_gate_makes_one_long_shake_one_keep() {
  RestGate gate;
  TEST_ASSERT_TRUE(gate.rested());  // nothing kept yet
  gate.onKeep(1000);
  TEST_ASSERT_FALSE(gate.rested());

  // The hand keeps going for two more seconds at 5 Hz, 2 g. The level dips
  // through zero twice per swing, but never for kRestMs.
  uint32_t t = 1000;
  for (; t < 3000; t += kSampleMs) {
    const float level = std::fabs(2.0f * std::sin(2.0f * kPi * 5.0f * static_cast<float>(t) / 1000.0f));
    gate.onSample(level, t);
    TEST_ASSERT_FALSE(gate.rested());
  }
  // It stops. Not yet at rest ... (rest is timed from the last strong sample,
  // which was two samples before the sine reached zero at 3000)
  for (; t < 3000 + kRestMs - 3 * kSampleMs; t += kSampleMs) {
    gate.onSample(0.02f, t);
    TEST_ASSERT_FALSE(gate.rested());
  }
  // ... and now it is, and stays so through the next shake until the next keep.
  for (; t < 3000 + kRestMs + 100; t += kSampleMs) {
    gate.onSample(0.02f, t);
  }
  TEST_ASSERT_TRUE(gate.rested());
  gate.onSample(2.0f, t);
  TEST_ASSERT_TRUE(gate.rested());

  // A sample hole (the beep, a redraw) while the hand is still going does not
  // count as rest: the first sample after it is strong again.
  gate.onKeep(10000);
  gate.onSample(1.5f, 10250);
  TEST_ASSERT_FALSE(gate.rested());
  gate.onSample(0.1f, 10400);
  TEST_ASSERT_FALSE(gate.rested());
  gate.onSample(0.1f, 10560);
  TEST_ASSERT_TRUE(gate.rested());
  gate.onKeep(20000);
  gate.reset();
  TEST_ASSERT_TRUE(gate.rested());
}

// ===========================================================================
// Format: TSV, Markdown, quotes.txt, file names
// ===========================================================================

void test_sanitize_strips_tabs_newlines_and_controls() {
  char out[64];
  TEST_ASSERT_EQUAL_UINT32(7, sanitizeField("  a\tb\r\nc \x1F\x7F d  ", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("a b c d", out);
  TEST_ASSERT_EQUAL_UINT32(0, sanitizeField("\t\n\r ", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_UINT32(0, sanitizeField(nullptr, out, sizeof(out)));

  // Cut to fit. One byte is one character, so any byte is a boundary.
  char small[6];
  sanitizeField("ab\xE9\xE9\xE9\x81", small, sizeof(small));  // "ab", three e-acute, an oe ligature
  TEST_ASSERT_EQUAL_STRING("ab\xE9\xE9\xE9", small);
  sanitizeField("abcdefgh", small, sizeof(small));
  TEST_ASSERT_EQUAL_STRING("abcde", small);
}

void test_sanitize_keeps_the_letters_stored_below_0x20() {
  // The reader's storage encoding keeps Czech and Hungarian letters and the
  // Spanish inverted marks at 0x01-0x08 and 0x0E-0x17. They are text.
  char out[64];
  sanitizeField("\x17Qu\xE9 hora es?", out, sizeof(out));  // inverted question mark first
  TEST_ASSERT_EQUAL_STRING("\x17Qu\xE9 hora es?", out);
  sanitizeField("p\x08\xEDtel\t\x16Hola!", out, sizeof(out));  // r-caron inside a word
  TEST_ASSERT_EQUAL_STRING("p\x08\xEDtel \x16Hola!", out);
  for (unsigned byte = 1; byte < 0x20; ++byte) {
    const char in[] = {'a', static_cast<char>(byte), 'b', '\0'};
    sanitizeField(in, out, sizeof(out));
    if (LatinText::isLowCustomSlotByte(static_cast<uint8_t>(byte))) {
      TEST_ASSERT_EQUAL_STRING_MESSAGE(in, out, "a storage letter was dropped");
    } else {
      TEST_ASSERT_EQUAL_STRING("a b", out);
    }
  }

  // The jump compares the stored first word with the reader's own word.
  QuoteBuilder builder(out, sizeof(out));
  builder.add("\x17Qu\xE9");
  builder.add("hora");
  builder.add("es?");
  builder.finish(false);
  TEST_ASSERT_EQUAL_STRING("\x17Qu\xE9 hora es?", out);
  KeepRecord record = sampleRecord();
  std::strcpy(record.text, out);
  char line[kMaxLineBytes];
  const size_t length = encodeTsvLine(record, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, length);
  KeepRecord parsed;
  TEST_ASSERT_TRUE(parseTsvLine(line, length - 1, parsed));
  char first[16];
  TEST_ASSERT_EQUAL_UINT32(4, firstQuoteWord(parsed.text, first, sizeof(first)));
  TEST_ASSERT_EQUAL_STRING("\x17Qu\xE9", first);
}

void test_storage_table_matches_the_reader() {
  // core/StorageText is an Arduino-free copy of src/text/LatinText.h.
  for (unsigned value = 0; value < 256; ++value) {
    const uint8_t byte = static_cast<uint8_t>(value);
    TEST_ASSERT_EQUAL(LatinText::isLowCustomSlotByte(byte), isStorageLetterByte(byte));
    const uint16_t codepoint = storageCodepoint(byte);
    if (codepoint == 0) {
      TEST_ASSERT_TRUE(byte < 0x20 || byte == 0x7F);
      TEST_ASSERT_EQUAL_UINT32(0, storageUtf8Length(byte));
      continue;
    }
    TEST_ASSERT_TRUE(codepoint < 0x800);  // two UTF-8 bytes at most
    TEST_ASSERT_EQUAL_UINT32(codepoint < 0x80 ? 1 : 2, storageUtf8Length(byte));
    if (byte == 0xA0) {
      continue;  // a no-break space: the reader turns it into a space on load
    }
    uint8_t back = 0;
    char message[48];
    std::snprintf(message, sizeof(message), "byte 0x%02X -> U+%04X", value, codepoint);
    TEST_ASSERT_TRUE_MESSAGE(LatinText::storageByteForCodepoint(codepoint, back), message);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(byte, back, message);
  }
  // Every character the reader can store comes back out of its byte.
  for (uint32_t codepoint = 0; codepoint < 0x3000; ++codepoint) {
    uint8_t byte = 0;
    if (LatinText::storageByteForCodepoint(codepoint, byte)) {
      TEST_ASSERT_EQUAL_UINT32(codepoint, storageCodepoint(byte));
    }
  }
  char utf8[2];
  TEST_ASSERT_EQUAL_UINT32(1, storageToUtf8('A', utf8));
  TEST_ASSERT_EQUAL_CHAR('A', utf8[0]);
  TEST_ASSERT_EQUAL_UINT32(2, storageToUtf8(0xE9, utf8));  // e-acute
  TEST_ASSERT_EQUAL_HEX8(0xC3, static_cast<uint8_t>(utf8[0]));
  TEST_ASSERT_EQUAL_HEX8(0xA9, static_cast<uint8_t>(utf8[1]));
  TEST_ASSERT_EQUAL_UINT32(2, storageToUtf8(0x08, utf8));  // r-caron, U+0159
  TEST_ASSERT_EQUAL_HEX8(0xC5, static_cast<uint8_t>(utf8[0]));
  TEST_ASSERT_EQUAL_HEX8(0x99, static_cast<uint8_t>(utf8[1]));
  TEST_ASSERT_EQUAL_UINT32(0, storageToUtf8('\n', utf8));
}

void test_tsv_round_trip_with_tabs_and_newlines() {
  KeepRecord record = sampleRecord();
  std::strcpy(record.title, "Middle\tmarch\nA Study");
  std::strcpy(record.chapter, "Chapter\t3\r\n");
  std::strcpy(record.text, "If we had\ta keen vision\nof all ordinary\r\nhuman life.");

  char line[kMaxLineBytes];
  const size_t length = encodeTsvLine(record, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, length);
  TEST_ASSERT_EQUAL_UINT32(std::strlen(line), length);
  // Exactly six tabs and one newline, the newline last.
  size_t tabs = 0;
  size_t newlines = 0;
  for (size_t i = 0; i < length; ++i) {
    tabs += line[i] == '\t';
    newlines += line[i] == '\n';
    TEST_ASSERT_TRUE(line[i] != '\r');
  }
  TEST_ASSERT_EQUAL_UINT32(6, tabs);
  TEST_ASSERT_EQUAL_UINT32(1, newlines);
  TEST_ASSERT_EQUAL_CHAR('\n', line[length - 1]);
  TEST_ASSERT_EQUAL_STRING(
      "1797768000\t/books/books/Middlemarch.rsvp\tMiddle march A Study\tChapter 3\t12345\t43\t"
      "If we had a keen vision of all ordinary human life.\n",
      line);

  KeepRecord parsed;
  TEST_ASSERT_TRUE(parseTsvLine(line, length - 1, parsed));
  TEST_ASSERT_EQUAL_UINT32(1797768000u, parsed.epoch);
  TEST_ASSERT_EQUAL_STRING("/books/books/Middlemarch.rsvp", parsed.bookPath);
  TEST_ASSERT_EQUAL_STRING("Middle march A Study", parsed.title);
  TEST_ASSERT_EQUAL_STRING("Chapter 3", parsed.chapter);
  TEST_ASSERT_EQUAL_UINT32(12345, parsed.wordIndex);
  TEST_ASSERT_EQUAL_UINT8(43, parsed.percent);
  TEST_ASSERT_EQUAL_STRING("If we had a keen vision of all ordinary human life.", parsed.text);
  TEST_ASSERT_FALSE(parsed.imported);

  // Encoding what was parsed gives the same line: the format is stable.
  char again[kMaxLineBytes];
  TEST_ASSERT_EQUAL_UINT32(length, encodeTsvLine(parsed, again, sizeof(again)));
  TEST_ASSERT_EQUAL_STRING(line, again);
}

void test_tsv_book_path_is_stored_byte_for_byte() {
  // The jump finds the book by this exact string. Collapsing the two spaces
  // (as text fields do) would make every keep from this book "not found".
  const char *path = "/books/books/Borges -  Ficciones .rsvp";
  KeepRecord record = sampleRecord();
  std::strcpy(record.bookPath, path);
  char line[kMaxLineBytes];
  const size_t length = encodeTsvLine(record, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, length);
  KeepRecord parsed;
  TEST_ASSERT_TRUE(parseTsvLine(line, length - 1, parsed));
  TEST_ASSERT_EQUAL_STRING(path, parsed.bookPath);

  char out[kMaxPathBytes];
  TEST_ASSERT_EQUAL_UINT32(std::strlen(path), copyPath(path, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING(path, out);
  TEST_ASSERT_EQUAL_UINT32(11, copyPath(" /b/ a .txt", out, sizeof(out)));  // leading space kept too
  TEST_ASSERT_EQUAL_STRING(" /b/ a .txt", out);

  // A path that cannot be stored exactly is not stored at all: the card then
  // says there is no book, instead of failing the lookup with a wrong name.
  std::strcpy(out, "stale");
  TEST_ASSERT_EQUAL_UINT32(0, copyPath("/books/a\tb.rsvp", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_UINT32(0, copyPath("/books/a\nb.rsvp", out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT32(0, copyPath(nullptr, out, sizeof(out)));
  const std::string tooLong = "/books/books/" + std::string(kMaxPathBytes, 'x') + ".rsvp";
  TEST_ASSERT_EQUAL_UINT32(0, copyPath(tooLong.c_str(), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  const std::string longest = "/" + std::string(kMaxPathBytes - 2, 'x');
  TEST_ASSERT_EQUAL_UINT32(kMaxPathBytes - 1, copyPath(longest.c_str(), out, sizeof(out)));

  // A record whose path holds a tab still makes a well-formed line.
  std::strcpy(record.bookPath, "/books/a\tb.rsvp");
  const size_t badLength = encodeTsvLine(record, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, badLength);
  TEST_ASSERT_TRUE(parseTsvLine(line, badLength - 1, parsed));
  TEST_ASSERT_EQUAL_STRING("", parsed.bookPath);
  TEST_ASSERT_EQUAL_STRING(record.text, parsed.text);
}

void test_tsv_clock_not_set_and_empty_chapter() {
  KeepRecord record = sampleRecord();
  record.epoch = 0;
  record.chapter[0] = '\0';
  record.percent = 250;  // clamped
  char line[kMaxLineBytes];
  const size_t length = encodeTsvLine(record, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, length);
  KeepRecord parsed;
  TEST_ASSERT_TRUE(parseTsvLine(line, length - 1, parsed));
  TEST_ASSERT_EQUAL_UINT32(0, parsed.epoch);
  TEST_ASSERT_EQUAL_STRING("", parsed.chapter);
  TEST_ASSERT_EQUAL_UINT8(100, parsed.percent);
}

void test_tsv_encode_refuses_empty_text_and_small_buffers() {
  KeepRecord record = sampleRecord();
  char line[kMaxLineBytes];
  std::strcpy(record.text, " \t\n ");
  TEST_ASSERT_EQUAL_UINT32(0, encodeTsvLine(record, line, sizeof(line)));

  record = sampleRecord();
  char tiny[40];
  TEST_ASSERT_EQUAL_UINT32(0, encodeTsvLine(record, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_STRING("", tiny);  // never a cut line

  // The largest record there can be still fits one index line.
  KeepRecord full;
  full.epoch = 4294967295u;
  full.wordIndex = 4294967295u;
  full.percent = 100;
  std::memset(full.bookPath, 'p', sizeof(full.bookPath) - 1);
  std::memset(full.title, 't', sizeof(full.title) - 1);
  std::memset(full.chapter, 'c', sizeof(full.chapter) - 1);
  std::memset(full.text, 'x', sizeof(full.text) - 1);
  const size_t length = encodeTsvLine(full, line, sizeof(line));
  TEST_ASSERT_GREATER_THAN_UINT32(0, length);
  KeepRecord parsed;
  TEST_ASSERT_TRUE(parseTsvLine(line, length - 1, parsed));
  TEST_ASSERT_EQUAL_UINT32(sizeof(full.text) - 1, std::strlen(parsed.text));
  char block[kMaxLineBytes];
  TEST_ASSERT_GREATER_THAN_UINT32(0, encodeMarkdownBlock(full, 0, block, sizeof(block)));
}

void test_tsv_parse_rejects_damaged_lines() {
  KeepRecord parsed;
  std::strcpy(parsed.text, "untouched");
  const char *bad[] = {
      "",
      "1797768000",
      "1797768000\t/b.rsvp\tTitle\tCh",                       // cut after four fields
      "1797768000\t/b.rsvp\tTitle\tCh\t12\t43",               // cut before the text
      "1797768000\t/b.rsvp\tTitle\tCh\t12\t43\t",             // empty text
      "1797768000\t/b.rsvp\tTitle\tCh\t12\t43\ta\textra",     // two lines run together
      "17977x8000\t/b.rsvp\tTitle\tCh\t12\t43\ttext",         // epoch not a number
      "1797768000\t/b.rsvp\tTitle\tCh\t-1\t43\ttext",         // word index not a number
      "1797768000\t/b.rsvp\tTitle\tCh\t12\t101\ttext",        // percent out of range
      "99999999999\t/b.rsvp\tTitle\tCh\t12\t43\ttext",        // epoch overflows
      "\t/b.rsvp\tTitle\tCh\t12\t43\ttext",                   // no epoch
  };
  for (const char *line : bad) {
    TEST_ASSERT_FALSE_MESSAGE(parseTsvLine(line, std::strlen(line), parsed), line);
  }
  TEST_ASSERT_EQUAL_STRING("untouched", parsed.text);  // a failed parse writes nothing
  TEST_ASSERT_FALSE(parseTsvLine(nullptr, 0, parsed));

  const char *ok = "0\t/b.rsvp\tTitle\t\t12\t43\ttext";
  TEST_ASSERT_TRUE(parseTsvLine(ok, std::strlen(ok), parsed));
  TEST_ASSERT_EQUAL_STRING("text", parsed.text);
}

void test_line_reader_ignores_a_truncated_last_line() {
  // Two keeps, then one cut off by a power loss half way through its text.
  KeepRecord record = sampleRecord();
  char line[kMaxLineBytes];
  const size_t length = encodeTsvLine(record, line, sizeof(line));
  std::string file = std::string(line, length) + std::string(line, length) + std::string(line, length - 20);

  char buffer[kMaxLineBytes];
  LineReader reader(buffer, sizeof(buffer));
  Lines lines;
  TEST_ASSERT_TRUE(reader.feed(file.data(), file.size(), collectLine, &lines));
  TEST_ASSERT_EQUAL_UINT32(2, lines.text.size());
  TEST_ASSERT_EQUAL_UINT32(0, lines.offsets[0]);
  TEST_ASSERT_EQUAL_UINT32(length, lines.offsets[1]);
  TEST_ASSERT_EQUAL_UINT32(length - 20, reader.danglingBytes());
  TEST_ASSERT_EQUAL_UINT32(2 * length, reader.completeBytes());
  KeepRecord parsed;
  for (const std::string &text : lines.text) {
    TEST_ASSERT_TRUE(parseTsvLine(text.data(), text.size(), parsed));
    TEST_ASSERT_EQUAL_STRING(record.text, parsed.text);
  }

  // A file that ends cleanly has nothing dangling.
  LineReader clean(buffer, sizeof(buffer));
  Lines cleanLines;
  clean.feed(file.data(), 2 * length, collectLine, &cleanLines);
  TEST_ASSERT_EQUAL_UINT32(2, cleanLines.text.size());
  TEST_ASSERT_EQUAL_UINT32(0, clean.danglingBytes());
}

void test_line_reader_chunks_crlf_long_lines_and_early_stop() {
  const std::string file = "alpha\r\nbeta\n\ngamma-is-far-too-long-for-the-buffer\ndelta\n";
  char buffer[16];
  // Fed in chunks of every size: the same lines come out.
  for (size_t chunk = 1; chunk <= file.size(); ++chunk) {
    LineReader reader(buffer, sizeof(buffer));
    Lines lines;
    for (size_t at = 0; at < file.size(); at += chunk) {
      const size_t size = at + chunk <= file.size() ? chunk : file.size() - at;
      TEST_ASSERT_TRUE(reader.feed(file.data() + at, size, collectLine, &lines));
    }
    TEST_ASSERT_EQUAL_UINT32(4, lines.text.size());
    TEST_ASSERT_EQUAL_STRING("alpha", lines.text[0].c_str());  // '\r' dropped
    TEST_ASSERT_EQUAL_STRING("beta", lines.text[1].c_str());
    TEST_ASSERT_EQUAL_STRING("", lines.text[2].c_str());
    TEST_ASSERT_EQUAL_STRING("delta", lines.text[3].c_str());
    TEST_ASSERT_EQUAL_UINT32(0, lines.offsets[0]);
    TEST_ASSERT_EQUAL_UINT32(7, lines.offsets[1]);
    TEST_ASSERT_EQUAL_UINT32(12, lines.offsets[2]);
    TEST_ASSERT_EQUAL_UINT32(file.size() - 6, lines.offsets[3]);
    TEST_ASSERT_EQUAL_UINT32(1, reader.skippedLines());  // the over-long one
    TEST_ASSERT_EQUAL_UINT32(0, reader.danglingBytes());
  }

  LineReader reader(buffer, sizeof(buffer));
  Lines first;
  first.stopAfter = 1;
  TEST_ASSERT_FALSE(reader.feed(file.data(), file.size(), collectLine, &first));
  TEST_ASSERT_EQUAL_UINT32(1, first.text.size());
}

void test_line_reader_flush_hands_out_a_last_line_without_newline() {
  // quotes.txt saved from an editor with no final newline: three quotes, not two.
  const std::string file = "one\ntwo -- B\r\nthree -- C";
  char buffer[32];
  for (size_t chunk = 1; chunk <= file.size(); ++chunk) {
    LineReader reader(buffer, sizeof(buffer));
    Lines lines;
    for (size_t at = 0; at < file.size(); at += chunk) {
      const size_t size = at + chunk <= file.size() ? chunk : file.size() - at;
      TEST_ASSERT_TRUE(reader.feed(file.data() + at, size, collectLine, &lines));
    }
    TEST_ASSERT_EQUAL_UINT32(2, lines.text.size());  // without flush: the strict index rule
    TEST_ASSERT_EQUAL_UINT32(10, reader.danglingBytes());
    TEST_ASSERT_TRUE(reader.flush(collectLine, &lines));
    TEST_ASSERT_EQUAL_UINT32(3, lines.text.size());
    TEST_ASSERT_EQUAL_STRING("three -- C", lines.text[2].c_str());
    TEST_ASSERT_EQUAL_UINT32(14, lines.offsets[2]);
    TEST_ASSERT_EQUAL_UINT32(0, reader.danglingBytes());
    TEST_ASSERT_TRUE(reader.flush(collectLine, &lines));  // once only
    TEST_ASSERT_EQUAL_UINT32(3, lines.text.size());
  }

  // A one-line file with no newline at all, and a '\r' left at its end.
  LineReader single(buffer, sizeof(buffer));
  Lines one;
  single.feed("Festina lente.\r", 15, collectLine, &one);
  TEST_ASSERT_EQUAL_UINT32(0, one.text.size());
  single.flush(collectLine, &one);
  TEST_ASSERT_EQUAL_UINT32(1, one.text.size());
  TEST_ASSERT_EQUAL_STRING("Festina lente.", one.text[0].c_str());
  KeepRecord quote;
  TEST_ASSERT_TRUE(parseQuoteLine(one.text[0].data(), one.text[0].size(), quote));
  TEST_ASSERT_EQUAL_STRING("Festina lente.", quote.text);

  // A file that ends with its newline has nothing to flush; an over-long last
  // line is skipped and counted, like any other.
  LineReader clean(buffer, sizeof(buffer));
  Lines cleanLines;
  clean.feed("a\nb\n", 4, collectLine, &cleanLines);
  clean.flush(collectLine, &cleanLines);
  TEST_ASSERT_EQUAL_UINT32(2, cleanLines.text.size());
  LineReader longTail(buffer, sizeof(buffer));
  Lines tail;
  const std::string longFile = "a\n" + std::string(100, 'x');
  longTail.feed(longFile.data(), longFile.size(), collectLine, &tail);
  TEST_ASSERT_TRUE(longTail.flush(collectLine, &tail));
  TEST_ASSERT_EQUAL_UINT32(1, tail.text.size());
  TEST_ASSERT_EQUAL_UINT32(1, longTail.skippedLines());

  // The callback's "stop" comes back from flush too.
  LineReader stopping(buffer, sizeof(buffer));
  Lines stop;
  stop.stopAfter = 1;
  stopping.feed("only", 4, collectLine, &stop);
  TEST_ASSERT_FALSE(stopping.flush(collectLine, &stop));
}

void test_markdown_is_utf8() {
  // The index keeps the reader's bytes; the export is read on a computer.
  KeepRecord record = sampleRecord();
  std::strcpy(record.title, "Caf\xE9");                             // Cafe with e-acute
  std::strcpy(record.chapter, "\x84\xE1st 1");                      // C-caron, a-acute, "st 1"
  std::strcpy(record.text, "\x17Qu\xE9 hora es, p\x08\xEDtel?");   // inverted ?, e-acute, r-caron, i-acute
  char out[kMaxMarkdownBytes];
  TEST_ASSERT_GREATER_THAN_UINT32(0, encodeMarkdownHeader(record.title, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("# Caf\xC3\xA9\n\n", out);
  const size_t length = encodeMarkdownBlock(record, 60, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT32(std::strlen(out), length);
  TEST_ASSERT_EQUAL_STRING(
      "> \xC2\xBFQu\xC3\xA9 hora es, p\xC5\x99\xC3\xADtel?\n"
      ">\n"
      "> -- *Caf\xC3\xA9*, \xC4\x8C\xC3\xA1st 1, 43%, 2026-12-20\n"
      "\n",
      out);

  // The index line keeps the bytes as they are.
  char line[kMaxLineBytes];
  TEST_ASSERT_GREATER_THAN_UINT32(0, encodeTsvLine(record, line, sizeof(line)));
  TEST_ASSERT_NOT_NULL(std::strstr(line, "\x17Qu\xE9 hora es, p\x08\xEDtel?"));

  // The largest record there can be, every character two bytes in UTF-8,
  // still fits one block; and what comes out is valid UTF-8.
  KeepRecord full;
  full.percent = 100;
  full.epoch = 4294967295u;
  std::memset(full.title, 0xE9, sizeof(full.title) - 1);
  std::memset(full.chapter, 0x08, sizeof(full.chapter) - 1);
  std::memset(full.text, 0x81, sizeof(full.text) - 1);
  const size_t fullLength = encodeMarkdownBlock(full, 0, out, sizeof(out));
  TEST_ASSERT_GREATER_THAN_UINT32(2 * (sizeof(full.text) - 1), fullLength);
  for (size_t i = 0; i < fullLength;) {
    const unsigned char lead = static_cast<unsigned char>(out[i]);
    if (lead < 0x80) {
      ++i;
      continue;
    }
    TEST_ASSERT_TRUE(lead >= 0xC2 && lead <= 0xDF);
    TEST_ASSERT_TRUE(i + 1 < fullLength);
    TEST_ASSERT_EQUAL_HEX8(0x80, static_cast<unsigned char>(out[i + 1]) & 0xC0);
    i += 2;
  }
  // Too small a buffer is refused whole, never cut inside a character.
  char small[24];
  TEST_ASSERT_EQUAL_UINT32(0, encodeMarkdownBlock(record, 0, small, sizeof(small)));
  TEST_ASSERT_EQUAL_STRING("", small);
}

void test_markdown_block_and_header() {
  const KeepRecord record = sampleRecord();
  char out[kMaxLineBytes];
  TEST_ASSERT_GREATER_THAN_UINT32(0, encodeMarkdownHeader(record.title, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("# Middlemarch\n\n", out);
  encodeMarkdownHeader("", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("# Untitled\n\n", out);

  size_t length = encodeMarkdownBlock(record, 60, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT32(std::strlen(out), length);
  TEST_ASSERT_EQUAL_STRING(
      "> If we had a keen vision of all ordinary human life.\n"
      ">\n"
      "> -- *Middlemarch*, Chapter 3, 43%, 2026-12-20\n"
      "\n",
      out);

  // The date is local: 23:30 UTC on the 20th is the 21st at UTC+1.
  KeepRecord late = record;
  late.epoch = 1797768000u + 11 * 3600 + 30 * 60;
  encodeMarkdownBlock(late, 60, out, sizeof(out));
  TEST_ASSERT_NOT_NULL(std::strstr(out, "2026-12-21"));
  encodeMarkdownBlock(late, 0, out, sizeof(out));
  TEST_ASSERT_NOT_NULL(std::strstr(out, "2026-12-20"));

  // Clock not set, no chapter: neither appears, and no stray separators.
  KeepRecord bare = record;
  bare.epoch = 0;
  bare.chapter[0] = '\0';
  encodeMarkdownBlock(bare, 0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING(
      "> If we had a keen vision of all ordinary human life.\n>\n> -- *Middlemarch*, 43%\n\n", out);

  bare.text[0] = '\0';
  TEST_ASSERT_EQUAL_UINT32(0, encodeMarkdownBlock(bare, 0, out, sizeof(out)));
  char tiny[20];
  TEST_ASSERT_EQUAL_UINT32(0, encodeMarkdownBlock(record, 0, tiny, sizeof(tiny)));
}

void test_quote_line_parsing() {
  KeepRecord quote;
  const char *withSource = "The unexamined life is not worth living. -- Socrates";
  TEST_ASSERT_TRUE(parseQuoteLine(withSource, std::strlen(withSource), quote));
  TEST_ASSERT_EQUAL_STRING("The unexamined life is not worth living.", quote.text);
  TEST_ASSERT_EQUAL_STRING("Socrates", quote.title);
  TEST_ASSERT_TRUE(quote.imported);
  TEST_ASSERT_EQUAL_STRING("", quote.bookPath);

  const char *plain = "Festina lente.";
  TEST_ASSERT_TRUE(parseQuoteLine(plain, std::strlen(plain), quote));
  TEST_ASSERT_EQUAL_STRING("Festina lente.", quote.text);
  TEST_ASSERT_EQUAL_STRING("", quote.title);

  // The LAST " -- " is the separator; one inside the quote is text.
  const char *dashes = "Yes -- and no -- Anon";
  TEST_ASSERT_TRUE(parseQuoteLine(dashes, std::strlen(dashes), quote));
  TEST_ASSERT_EQUAL_STRING("Yes -- and no", quote.text);
  TEST_ASSERT_EQUAL_STRING("Anon", quote.title);

  // A byte-order mark, tabs, and a separator with nothing before it.
  const char *bom = "\xEF\xBB\xBF" "First\tline";
  TEST_ASSERT_TRUE(parseQuoteLine(bom, std::strlen(bom), quote));
  TEST_ASSERT_EQUAL_STRING("First line", quote.text);
  const char *onlySource = " -- Someone";
  TEST_ASSERT_TRUE(parseQuoteLine(onlySource, std::strlen(onlySource), quote));
  TEST_ASSERT_EQUAL_STRING("-- Someone", quote.text);
  TEST_ASSERT_EQUAL_STRING("", quote.title);

  // The store hands lines over already converted from UTF-8 to the reader's
  // bytes (RsvpText::normalizeDisplayText): "Cosi e la vita" with two graves.
  const char *accented = "Cos\xEC \xE8 la vita -- Pap\xE0";
  TEST_ASSERT_TRUE(parseQuoteLine(accented, std::strlen(accented), quote));
  TEST_ASSERT_EQUAL_STRING("Cos\xEC \xE8 la vita", quote.text);
  TEST_ASSERT_EQUAL_STRING("Pap\xE0", quote.title);
  TEST_ASSERT_EQUAL_UINT32(4, countWords(quote.text));

  TEST_ASSERT_FALSE(parseQuoteLine("", 0, quote));
  TEST_ASSERT_FALSE(parseQuoteLine("   \t ", 5, quote));
  TEST_ASSERT_FALSE(parseQuoteLine("\xEF\xBB\xBF", 3, quote));
}

void test_file_title_is_safe_for_fat() {
  char out[80];
  fileTitle("Middlemarch", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Middlemarch", out);
  fileTitle("  War & Peace: Vol. 1/2  ", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("War _ Peace_ Vol_ 1_2", out);
  fileTitle("\xC3\x89lan vital", out, sizeof(out));  // E-acute + "lan vital"
  TEST_ASSERT_EQUAL_STRING("lan vital", out);
  fileTitle("a\\b:c*d?e\"f<g>h|i", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("a_b_c_d_e_f_g_h_i", out);
  fileTitle("..", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("untitled", out);
  fileTitle("", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("untitled", out);
  fileTitle(nullptr, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("untitled", out);
  fileTitle("\xE6\x97\xA5\xE6\x9C\xAC", out, sizeof(out));  // no ASCII at all
  TEST_ASSERT_EQUAL_STRING("untitled", out);
  fileTitle("Trailing dots and spaces. . .", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Trailing dots and spaces", out);

  const std::string longTitle(200, 'A');
  TEST_ASSERT_EQUAL_UINT32(kMaxFileTitleChars, fileTitle(longTitle.c_str(), out, sizeof(out)));
  for (const char *c = out; *c != '\0'; ++c) {
    TEST_ASSERT_TRUE(*c != '/' && *c != '\\' && *c != '.');
  }
}

void test_word_helpers() {
  TEST_ASSERT_EQUAL_UINT32(0, countWords(""));
  TEST_ASSERT_EQUAL_UINT32(0, countWords(nullptr));
  TEST_ASSERT_EQUAL_UINT32(4, countWords("  one two  three four "));

  char out[64];
  TEST_ASSERT_EQUAL_UINT32(13, limitWords("one two three", 30, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("one two three", out);
  limitWords("one two three four five", 3, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("one two three ...", out);
  limitWords("one two three", 3, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("one two three", out);  // exactly at the limit: not cut

  const std::string forty = words(40);
  char card[kMaxTextBytes];
  limitWords(forty.c_str(), kCardMaxWords, card, sizeof(card));
  TEST_ASSERT_EQUAL_UINT32(kCardMaxWords + 1, countWords(card));  // 30 words and "..."
  TEST_ASSERT_EQUAL_STRING("...", card + std::strlen(card) - 3);

  char first[16];
  TEST_ASSERT_EQUAL_UINT32(2, firstQuoteWord("If we had", first, sizeof(first)));
  TEST_ASSERT_EQUAL_STRING("If", first);
  firstQuoteWord("... \"keen vision of ...", first, sizeof(first));
  TEST_ASSERT_EQUAL_STRING("\"keen", first);
  firstQuoteWord("...and", first, sizeof(first));  // a word that merely starts with dots
  TEST_ASSERT_EQUAL_STRING("...and", first);
  TEST_ASSERT_EQUAL_UINT32(0, firstQuoteWord("...", first, sizeof(first)));
  TEST_ASSERT_EQUAL_UINT32(0, firstQuoteWord("", first, sizeof(first)));
  // Too long to compare: empty, so the jump skips the check rather than failing it.
  TEST_ASSERT_EQUAL_UINT32(0, firstQuoteWord("Donaudampfschifffahrtsgesellschaft", first, sizeof(first)));
  TEST_ASSERT_EQUAL_STRING("", first);

  char label[32];
  tinyLabel("Caf\xE9 \x08\x81\tx", label, sizeof(label));  // e-acute, r-caron, oe ligature
  TEST_ASSERT_EQUAL_STRING("Caf? ?? x", label);  // one '?' per character; none vanish
}

void test_kept_note_names_the_sentence() {
  // Paused, nothing replays: the footer says which sentence was taken.
  char note[kKeptNoteMaxChars + 1];
  TEST_ASSERT_EQUAL_UINT32(20, keptNote("KEPT: ", "Festina lente.", kKeptNoteMaxChars, note, sizeof(note)));
  TEST_ASSERT_EQUAL_STRING("KEPT: Festina lente.", note);
  keptNote("KEPT: ", "It was the best of times, it was the worst of times.", kKeptNoteMaxChars, note,
           sizeof(note));
  TEST_ASSERT_EQUAL_STRING("KEPT: It was the best of times, it ...", note);
  keptNote("KEPT INSTEAD: ", "... Caf\xE9 p\x08\xEDtel", kKeptNoteMaxChars, note, sizeof(note));
  TEST_ASSERT_EQUAL_STRING("KEPT INSTEAD: ... Caf? p??tel", note);  // the footer font is ASCII only

  // Never longer than asked, whatever the words; whole words only.
  const std::string longWord(80, 'w');
  TEST_ASSERT_TRUE(keptNote("KEPT: ", longWord.c_str(), kKeptNoteMaxChars, note, sizeof(note)) <=
                   kKeptNoteMaxChars);
  TEST_ASSERT_EQUAL_STRING("KEPT: ...", note);
  for (size_t maxChars = 0; maxChars <= kKeptNoteMaxChars; ++maxChars) {
    char guarded[kKeptNoteMaxChars + 8];
    std::memset(guarded, '#', sizeof(guarded));
    const size_t length = keptNote("KEPT: ", "one two three four five six seven eight nine", maxChars,
                                   guarded, kKeptNoteMaxChars + 1);
    TEST_ASSERT_TRUE(length <= maxChars);
    TEST_ASSERT_EQUAL_UINT32(length, std::strlen(guarded));
    for (size_t i = kKeptNoteMaxChars + 1; i < sizeof(guarded); ++i) {
      TEST_ASSERT_EQUAL_CHAR('#', guarded[i]);
    }
  }
  TEST_ASSERT_EQUAL_UINT32(6, keptNote("KEPT: ", "", kKeptNoteMaxChars, note, sizeof(note)));
  TEST_ASSERT_EQUAL_UINT32(0, keptNote("KEPT: ", "x", kKeptNoteMaxChars, note, 0));
}

void test_quote_builder_joins_trims_and_never_overflows() {
  char out[64];
  QuoteBuilder plain(out, sizeof(out));
  TEST_ASSERT_TRUE(plain.add("If"));
  TEST_ASSERT_TRUE(plain.add("we"));
  TEST_ASSERT_TRUE(plain.add(""));  // skipped, not an error
  TEST_ASSERT_TRUE(plain.add("had."));
  TEST_ASSERT_EQUAL_UINT32(10, plain.finish(false));
  TEST_ASSERT_EQUAL_STRING("If we had.", out);
  TEST_ASSERT_EQUAL_UINT32(3, plain.wordCount());

  // A sentence trimmed at both ends.
  QuoteBuilder trimmed(out, sizeof(out));
  trimmed.addEllipsis();
  trimmed.add("keen");
  trimmed.add("vision");
  trimmed.finish(true);
  TEST_ASSERT_EQUAL_STRING("... keen vision ...", out);
  TEST_ASSERT_EQUAL_UINT32(2, trimmed.wordCount());
  char first[16];
  firstQuoteWord(out, first, sizeof(first));
  TEST_ASSERT_EQUAL_STRING("keen", first);

  // Buffer too small: whole words only, closed with "...", guard bytes intact.
  char guarded[24];
  std::memset(guarded, '#', sizeof(guarded));
  QuoteBuilder small(guarded, 16);
  size_t added = 0;
  for (int i = 0; i < 10; ++i) {
    if (!small.add("word")) {
      break;
    }
    ++added;
  }
  TEST_ASSERT_TRUE(small.truncated());
  TEST_ASSERT_FALSE(small.add("more"));
  const size_t length = small.finish(false);
  TEST_ASSERT_EQUAL_UINT32(2, added);
  TEST_ASSERT_EQUAL_STRING("word word ...", guarded);
  TEST_ASSERT_TRUE(length < 16);
  for (size_t i = 16; i < sizeof(guarded); ++i) {
    TEST_ASSERT_EQUAL_CHAR('#', guarded[i]);
  }

  // Tabs inside a word cannot reach the index.
  QuoteBuilder dirty(out, sizeof(out));
  dirty.add("a\tb");
  dirty.add("c\n");
  dirty.finish(false);
  TEST_ASSERT_EQUAL_STRING("a b c", out);
}

// ===========================================================================
// Return point
// ===========================================================================

// Book A is where the reader was; B is the book a jump opened; C is a third.
constexpr char kBookA[] = "/books/books/a.rsvp";
constexpr char kBookB[] = "/books/books/b.rsvp";
constexpr char kBookC[] = "/books/books/c.rsvp";

// Reading A at `origIndex`, jumped to word `jumpIndex` of `destPath`, which
// had been at `destIndex`.
ReturnPoint pointFor(uint32_t origIndex, const char *destPath, uint32_t destIndex, uint32_t jumpIndex) {
  ReturnPoint point;
  point.valid = true;
  std::strcpy(point.origPath, kBookA);
  point.origIndex = origIndex;
  std::strcpy(point.destPath, destPath);
  point.destIndex = destIndex;
  point.jumpIndex = jumpIndex;
  return point;
}

JumpInput jumpFrom(const char *currentPath, uint32_t currentIndex, const char *destPath, uint32_t jumpIndex,
                   uint32_t destSaved, uint32_t oldDestSaved) {
  JumpInput in;
  in.haveCurrent = true;
  in.currentPath = currentPath;
  in.currentIndex = currentIndex;
  in.destPath = destPath;
  in.jumpIndex = jumpIndex;
  in.destSaved = destSaved;
  in.oldDestSaved = oldDestSaved;
  return in;
}

void test_return_near_jump_target() {
  TEST_ASSERT_TRUE(nearJumpTarget(1200, 1200));
  TEST_ASSERT_TRUE(nearJumpTarget(1200 + kReturnNearWords, 1200));
  TEST_ASSERT_FALSE(nearJumpTarget(1200 + kReturnNearWords + 1, 1200));
  TEST_ASSERT_TRUE(nearJumpTarget(0, 1200));  // scrubbed back a little
  TEST_ASSERT_FALSE(nearJumpTarget(0, kReturnNearWords + 1));
  // Unknown is never "near": nothing old is put back on a guess.
  TEST_ASSERT_FALSE(nearJumpTarget(kNoPosition, 1200));
  TEST_ASSERT_FALSE(nearJumpTarget(1200, kNoPosition));
  TEST_ASSERT_FALSE(nearJumpTarget(kNoPosition, kNoPosition));
}

void test_return_same_book_is_one_open() {
  const ReturnPoint point = pointFor(5000, kBookA, 5000, 1200);
  // Peeked at the keep and read a page of it: straight back to the old word.
  ReturnPlan plan = planReturn(point, 1500, 1500);
  TEST_ASSERT_EQUAL_UINT32(1, plan.count);
  TEST_ASSERT_EQUAL_STRING(kBookA, plan.steps[0].path);
  TEST_ASSERT_EQUAL_UINT32(5000, plan.steps[0].index);
  TEST_ASSERT_FALSE(plan.steps[0].stayInLab);
  TEST_ASSERT_FALSE(returnNeedsConfirm(point, 1500));
  TEST_ASSERT_TRUE(returnIsSameBook(point));
  TEST_ASSERT_EQUAL_UINT32(5000, returnDestIndex(point));

  // Read on for 150 pages from the keep. The stored word is still the only
  // record of the old place, so it stays reachable, but the deck asks first.
  plan = planReturn(point, 40000, 40000);
  TEST_ASSERT_EQUAL_UINT32(1, plan.count);
  TEST_ASSERT_EQUAL_UINT32(5000, plan.steps[0].index);
  TEST_ASSERT_TRUE(returnNeedsConfirm(point, 40000));

  // No destination recorded at all is also a single open in the origin's book.
  ReturnPoint bare = point;
  bare.destPath[0] = '\0';
  bare.destIndex = kNoPosition;
  TEST_ASSERT_EQUAL_UINT32(1, planReturn(bare, 1500, 1500).count);
  TEST_ASSERT_EQUAL_STRING(kBookA, returnDestPath(bare));
  TEST_ASSERT_EQUAL_UINT32(5000, returnDestIndex(bare));

  TEST_ASSERT_EQUAL_UINT32(0, planReturn(ReturnPoint{}, 0, 0).count);  // nothing stored
  TEST_ASSERT_FALSE(returnNeedsConfirm(ReturnPoint{}, 0));
}

void test_return_other_book_restores_destination_first() {
  const ReturnPoint point = pointFor(5000, kBookB, 777, 1200);
  // Peeked in B (now a few words past the keep), A untouched since the jump.
  ReturnPlan plan = planReturn(point, 5000, 1260);
  TEST_ASSERT_EQUAL_UINT32(2, plan.count);
  // First the book the jump opened gets its old place back, silently ...
  TEST_ASSERT_EQUAL_STRING(kBookB, plan.steps[0].path);
  TEST_ASSERT_EQUAL_UINT32(777, plan.steps[0].index);
  TEST_ASSERT_TRUE(plan.steps[0].stayInLab);
  // ... then the reader goes home.
  TEST_ASSERT_EQUAL_STRING(kBookA, plan.steps[1].path);
  TEST_ASSERT_EQUAL_UINT32(5000, plan.steps[1].index);
  TEST_ASSERT_FALSE(plan.steps[1].stayInLab);
  TEST_ASSERT_FALSE(returnNeedsConfirm(point, 1260));  // two books: nothing newer is at risk

  // A book that had never been opened goes back to its first word.
  ReturnPoint fresh = point;
  fresh.destIndex = kNoPosition;
  plan = planReturn(fresh, 5000, 1260);
  TEST_ASSERT_EQUAL_UINT32(2, plan.count);
  TEST_ASSERT_EQUAL_UINT32(0, plan.steps[0].index);
}

void test_return_never_puts_an_old_place_over_a_newer_one() {
  const ReturnPoint point = pointFor(5000, kBookB, 777, 1200);

  // Drawn in: 150 pages of B read since the jump. B stays where it is; only
  // the origin is reopened.
  ReturnPlan plan = planReturn(point, 5000, 46200);
  TEST_ASSERT_EQUAL_UINT32(1, plan.count);
  TEST_ASSERT_EQUAL_STRING(kBookA, plan.steps[0].path);
  TEST_ASSERT_EQUAL_UINT32(5000, plan.steps[0].index);
  TEST_ASSERT_FALSE(plan.steps[0].stayInLab);

  // Went back to A through the Books menu and read on to word 20000. The
  // stored 5000 is stale: A opens at its own newest place. B, still at the
  // keep, does get its old place back.
  plan = planReturn(point, 20000, 1200);
  TEST_ASSERT_EQUAL_UINT32(2, plan.count);
  TEST_ASSERT_EQUAL_STRING(kBookB, plan.steps[0].path);
  TEST_ASSERT_EQUAL_UINT32(777, plan.steps[0].index);
  TEST_ASSERT_EQUAL_STRING(kBookA, plan.steps[1].path);
  TEST_ASSERT_EQUAL_UINT32(20000, plan.steps[1].index);

  // Both moved on: one open, at A's newest place.
  plan = planReturn(point, 20000, 46200);
  TEST_ASSERT_EQUAL_UINT32(1, plan.count);
  TEST_ASSERT_EQUAL_UINT32(20000, plan.steps[0].index);

  // Nothing saved for A (should not happen): the stored word is the fallback.
  plan = planReturn(point, kNoPosition, 46200);
  TEST_ASSERT_EQUAL_UINT32(5000, plan.steps[0].index);

  // A point stored without a jump index: nothing is known, nothing is put back.
  ReturnPoint legacy = point;
  legacy.jumpIndex = kNoPosition;
  TEST_ASSERT_EQUAL_UINT32(1, planReturn(legacy, 5000, 1200).count);
}

void test_jump_plan_first_jump_and_demo_text() {
  const ReturnPoint none;
  ReturnPoint updated;
  // Reading A at 5000, tap a keep at word 1200 of B (B was at 777).
  JumpPlan plan = planJump(none, jumpFrom(kBookA, 5000, kBookB, 1200, 777, kNoPosition), updated);
  TEST_ASSERT_TRUE(plan.pointChanged);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_TRUE(updated.valid);
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookB, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(777, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(1200, updated.jumpIndex);

  // A keep from the book that is open: one book, one old place.
  plan = planJump(none, jumpFrom(kBookA, 5000, kBookA, 1200, 5000, kNoPosition), updated);
  TEST_ASSERT_TRUE(plan.pointChanged);
  TEST_ASSERT_TRUE(returnIsSameBook(updated));
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(1200, updated.jumpIndex);

  // A book never opened before.
  planJump(none, jumpFrom(kBookA, 5000, kBookB, 1200, kNoPosition, kNoPosition), updated);
  TEST_ASSERT_EQUAL_UINT32(kNoPosition, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(0, returnDestIndex(updated));

  // Demo text open: no place to lose, nothing stored, an existing point untouched.
  JumpInput demo = jumpFrom("", 0, kBookB, 1200, 777, kNoPosition);
  demo.haveCurrent = false;
  plan = planJump(none, demo, updated);
  TEST_ASSERT_FALSE(plan.pointChanged);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_FALSE(updated.valid);
  const ReturnPoint existing = pointFor(5000, kBookB, 777, 1200);
  plan = planJump(existing, demo, updated);
  TEST_ASSERT_FALSE(plan.pointChanged);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(1200, updated.jumpIndex);
}

void test_jump_plan_keeps_the_first_origin_while_peeking() {
  // Reading A at 5000, jumped to B at 1200 (B had been at 777), read 60 words.
  const ReturnPoint point = pointFor(5000, kBookB, 777, 1200);
  ReturnPoint updated;

  // Another keep from B: the origin stands and so does B's old place.
  JumpPlan plan = planJump(point, jumpFrom(kBookB, 1260, kBookB, 9000, 1260, 1260), updated);
  TEST_ASSERT_TRUE(plan.pointChanged);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookB, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(777, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(9000, updated.jumpIndex);  // "near" now means near the new keep

  // A keep from a third book: B gets its old place back first, C is recorded.
  plan = planJump(point, jumpFrom(kBookB, 1260, kBookC, 300, 42, 1260), updated);
  TEST_ASSERT_TRUE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookC, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(42, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(300, updated.jumpIndex);

  // A keep from A itself: home again, at another spot. B gets its old place
  // back, and what is left is a one-book point at A's own saved place.
  plan = planJump(point, jumpFrom(kBookB, 1260, kBookA, 2500, 5000, 1260), updated);
  TEST_ASSERT_TRUE(plan.restoreOldDestination);
  TEST_ASSERT_TRUE(returnIsSameBook(updated));
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(2500, updated.jumpIndex);

  // The first jump stayed inside A (to word 1200), and the next keep is in B:
  // A is put back to word 5000 before it is left, so its own saved place is
  // the old place again.
  const ReturnPoint inside = pointFor(5000, kBookA, 5000, 1200);
  plan = planJump(inside, jumpFrom(kBookA, 1260, kBookB, 300, 777, 1260), updated);
  TEST_ASSERT_TRUE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookA, returnDestPath(inside));
  TEST_ASSERT_EQUAL_UINT32(5000, returnDestIndex(inside));
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookB, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(777, updated.destIndex);
  // ... and another keep inside A just moves the jump index.
  plan = planJump(inside, jumpFrom(kBookA, 1260, kBookA, 3000, 1260, 1260), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(3000, updated.jumpIndex);
}

void test_jump_plan_starts_over_when_the_reader_has_moved_on() {
  const ReturnPoint point = pointFor(5000, kBookB, 777, 1200);
  ReturnPoint updated;

  // Went home through the Books menu and read A on to 20000; B still sits at
  // the keep. A keep from A: the place to come back to is 20000, not 5000,
  // and B gets its old place back on the way.
  JumpPlan plan = planJump(point, jumpFrom(kBookA, 20000, kBookA, 2500, 20000, 1200), updated);
  TEST_ASSERT_TRUE(plan.restoreOldDestination);
  TEST_ASSERT_TRUE(returnIsSameBook(updated));
  TEST_ASSERT_EQUAL_UINT32(20000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(2500, updated.jumpIndex);
  TEST_ASSERT_EQUAL_UINT32(20000, planReturn(updated, 2500, 2500).steps[0].index);

  // Same, but the keep is in B again: B's old place is still on record.
  plan = planJump(point, jumpFrom(kBookA, 20000, kBookB, 9000, 1200, 1200), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(20000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(777, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(9000, updated.jumpIndex);

  // Read B on for a week (to 46200), then a keep from C: B is the place to
  // come back to and is NOT rewound to 777.
  plan = planJump(point, jumpFrom(kBookB, 46200, kBookC, 300, 42, 46200), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookB, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(46200, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookC, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(42, updated.destIndex);

  // ... or another keep from B itself: one book, old place 46200.
  plan = planJump(point, jumpFrom(kBookB, 46200, kBookB, 9000, 46200, 46200), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_TRUE(returnIsSameBook(updated));
  TEST_ASSERT_EQUAL_STRING(kBookB, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(46200, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(46200, updated.destIndex);

  // Reading a third book C when the next keep is tapped: C is the origin. B,
  // untouched at the keep, is put back; had it been read on, it is left.
  plan = planJump(point, jumpFrom(kBookC, 60, kBookA, 2500, 5000, 1200), updated);
  TEST_ASSERT_TRUE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_STRING(kBookC, updated.origPath);
  TEST_ASSERT_EQUAL_UINT32(60, updated.origIndex);
  TEST_ASSERT_EQUAL_STRING(kBookA, updated.destPath);
  TEST_ASSERT_EQUAL_UINT32(5000, updated.destIndex);
  plan = planJump(point, jumpFrom(kBookC, 60, kBookA, 2500, 5000, 46200), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);

  // One book, read on far past the keep, then another keep from it: the newer
  // place (40000) replaces the stored 5000 instead of being lost to the jump.
  const ReturnPoint inside = pointFor(5000, kBookA, 5000, 1200);
  plan = planJump(inside, jumpFrom(kBookA, 40000, kBookA, 3000, 40000, 40000), updated);
  TEST_ASSERT_FALSE(plan.restoreOldDestination);
  TEST_ASSERT_EQUAL_UINT32(40000, updated.origIndex);
  TEST_ASSERT_EQUAL_UINT32(40000, updated.destIndex);
  TEST_ASSERT_EQUAL_UINT32(3000, updated.jumpIndex);
}

// ===========================================================================
// Card layout and shuffle
// ===========================================================================

void test_card_layout_picks_the_largest_scale_that_fits() {
  // 616 px: 30 characters per line at 60 percent, 61 at 30 percent.
  const std::string shortText = words(12);  // 59 characters: 2 lines at 60
  CardLayout layout = layoutCard(shortText.c_str(), kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(60, layout.scalePercent);
  TEST_ASSERT_EQUAL_UINT8(2, layout.lineCount);
  TEST_ASSERT_FALSE(layout.truncated);
  TEST_ASSERT_EQUAL_STRING("word word word word word word", lineOf(shortText.c_str(), layout.lines[0]).c_str());

  const std::string medium = words(20);  // 99 characters: too much for 3 x 30
  layout = layoutCard(medium.c_str(), kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(48, layout.scalePercent);
  TEST_ASSERT_LESS_OR_EQUAL_UINT8(kCardMaxLines, layout.lineCount);

  const std::string longer = words(30);  // 149 characters
  layout = layoutCard(longer.c_str(), kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(30, layout.scalePercent);
  TEST_ASSERT_FALSE(layout.truncated);

  // Every line is inside the width and the lines cover every word in order.
  std::string joined;
  for (uint8_t i = 0; i < layout.lineCount; ++i) {
    const std::string line = lineOf(longer.c_str(), layout.lines[i]);
    TEST_ASSERT_LESS_OR_EQUAL_INT(kCardTextWidthPx, measureFixed(nullptr, line.data(), line.size(), 30));
    TEST_ASSERT_TRUE(line.front() != ' ' && line.back() != ' ');
    joined += (i == 0 ? "" : " ") + line;
  }
  TEST_ASSERT_EQUAL_STRING(longer.c_str(), joined.c_str());
}

void test_card_layout_cuts_what_cannot_fit() {
  const std::string huge = words(60);  // 299 characters: more than 3 x 61
  int measured = 0;
  const CardLayout layout = layoutCard(huge.c_str(), kCardTextWidthPx, measureFixed, &measured);
  TEST_ASSERT_EQUAL_UINT8(30, layout.scalePercent);
  TEST_ASSERT_EQUAL_UINT8(kCardMaxLines, layout.lineCount);
  TEST_ASSERT_TRUE(layout.truncated);
  // The last line leaves room for " ...".
  const CardLine &last = layout.lines[layout.lineCount - 1];
  TEST_ASSERT_LESS_OR_EQUAL_INT(kCardTextWidthPx,
                                measureFixed(nullptr, nullptr, last.length + 4, layout.scalePercent));
  TEST_ASSERT_TRUE(measured < 2000);  // bounded work per card

  // One word wider than the card: placed alone rather than looping or vanishing.
  const std::string monster(100, 'x');
  const CardLayout wide = layoutCard(monster.c_str(), kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(1, wide.lineCount);
  TEST_ASSERT_EQUAL_UINT8(30, wide.scalePercent);

  const CardLayout empty = layoutCard("", kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(0, empty.lineCount);
  const CardLayout spaces = layoutCard("   ", kCardTextWidthPx, measureFixed, nullptr);
  TEST_ASSERT_EQUAL_UINT8(0, spaces.lineCount);
  CardLayout out;
  TEST_ASSERT_FALSE(wrapCard(monster.c_str(), 60, kCardTextWidthPx, measureFixed, nullptr, out));
}

void test_shuffle_bag_shows_every_quote_before_any_repeat() {
  ShuffleBag bag;
  bag.reset(10, 12345);
  size_t previous = SIZE_MAX;
  for (int round = 0; round < 50; ++round) {
    bool seen[10] = {};
    for (int i = 0; i < 10; ++i) {
      const size_t value = bag.next();
      TEST_ASSERT_LESS_THAN_UINT32(10, value);
      TEST_ASSERT_FALSE(seen[value]);            // no repeat inside a round
      TEST_ASSERT_TRUE(value != previous);       // nor across the reshuffle
      seen[value] = true;
      previous = value;
    }
  }

  // The order is actually shuffled, and differs between seeds.
  ShuffleBag a;
  ShuffleBag b;
  a.reset(20, 1);
  b.reset(20, 2);
  int inOrder = 0;
  int same = 0;
  for (size_t i = 0; i < 20; ++i) {
    const size_t x = a.next();
    const size_t y = b.next();
    inOrder += x == i;
    same += x == y;
  }
  TEST_ASSERT_LESS_THAN_INT(20, inOrder);
  TEST_ASSERT_LESS_THAN_INT(20, same);

  ShuffleBag one;
  one.reset(1, 7);
  TEST_ASSERT_EQUAL_UINT32(0, one.next());
  TEST_ASSERT_EQUAL_UINT32(0, one.next());
  ShuffleBag none;
  none.reset(0, 7);
  TEST_ASSERT_EQUAL_UINT32(0, none.next());
  ShuffleBag capped;
  capped.reset(1000, 7);
  TEST_ASSERT_EQUAL_UINT32(kFaceMaxQuotes, capped.count());
}

void test_spec_constants() {
  // The numbers the spec names. A deliberate retune changes this test too.
  TEST_ASSERT_EQUAL_UINT32(2000, kStandStillMs);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, kKnockPeakG);
  TEST_ASSERT_EQUAL_UINT32(60, kKnockMaxWidthMs);
  TEST_ASSERT_EQUAL_UINT32(150, kKnockGapMinMs);
  TEST_ASSERT_EQUAL_UINT32(400, kKnockGapMaxMs);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.12f, kKnockQuietG);
  TEST_ASSERT_EQUAL_UINT32(200, kKnockQuietMs);
  TEST_ASSERT_EQUAL_UINT32(3, kBurstMaxKeeps);
  TEST_ASSERT_EQUAL_UINT32(60000, kBurstWindowMs);
  TEST_ASSERT_EQUAL_UINT32(32, kWordHistorySize);
  TEST_ASSERT_EQUAL_UINT32(350, kKeepReactionMs);
  TEST_ASSERT_EQUAL_UINT32(3, kNewSentenceGraceWords);
  TEST_ASSERT_EQUAL_UINT32(600, kNewSentenceGraceMs);
  TEST_ASSERT_EQUAL_UINT32(80, kMaxSentenceScanWords);
  TEST_ASSERT_EQUAL_UINT32(40, kTrimWordsEachSide);
  TEST_ASSERT_EQUAL_UINT32(1200, kNoteMs);
  TEST_ASSERT_EQUAL_UINT32(3000, kSwapWindowMs);
  TEST_ASSERT_EQUAL_UINT32(500, kMaxKeepsakes);
  TEST_ASSERT_EQUAL_UINT32(30, kCardMaxWords);
  TEST_ASSERT_EQUAL_UINT32(800, kDeleteHoldMs);
  TEST_ASSERT_EQUAL_UINT32(64, kFaceMaxQuotes);
  TEST_ASSERT_EQUAL_UINT32(25, kFaceMaxWords);
  TEST_ASSERT_EQUAL_UINT32(300000, kQuoteDwellMs);
  TEST_ASSERT_EQUAL_INT(616, kCardTextWidthPx);
  const uint8_t scales[] = {60, 48, 38, 30};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(scales, kCardScalePercents, 4);
  // Not in the spec; added when the review found what they guard against.
  TEST_ASSERT_EQUAL_UINT32(40, kKnockSettleMs);
  TEST_ASSERT_EQUAL_UINT32(800, kSwapGraceMs);
  TEST_ASSERT_EQUAL_UINT32(1000, kPauseToGestureMs);
  TEST_ASSERT_EQUAL_UINT32(2000, kReturnNearWords);
  TEST_ASSERT_TRUE(kKnockSettleMs < kKnockGapMinMs - kKnockMaxWidthMs);  // a knock is over before its partner
  TEST_ASSERT_TRUE(kMaxMarkdownBytes >= kMaxLineBytes);
  // The trimmed sentence and its ellipses always fit the text field.
  TEST_ASSERT_TRUE(kMaxLineBytes > kMaxPathBytes + kMaxTitleBytes + kMaxChapterBytes + kMaxTextBytes + 32);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_shake_config_is_the_spec);
  RUN_TEST(test_shake_accepts_deliberate_5hz_shake);
  RUN_TEST(test_shake_accepts_4_to_6hz);
  RUN_TEST(test_shake_rejects_walking_and_jogging);
  RUN_TEST(test_shake_rejects_set_down_bump);
  RUN_TEST(test_shake_rejects_duplicated_sample_stream);
  RUN_TEST(test_shake_tolerates_40ms_sample_holes);
  RUN_TEST(test_shake_refractory_blocks_an_immediate_second_fire);

  RUN_TEST(test_knock_accepts_double_knock_on_a_still_bar);
  RUN_TEST(test_knock_rejects_single_knock);
  RUN_TEST(test_knock_rejects_triple_burst);
  RUN_TEST(test_knock_rejects_gap_outside_limits);
  RUN_TEST(test_knock_rejects_a_shake);
  RUN_TEST(test_knock_rejects_set_down_bump_and_long_shove);
  RUN_TEST(test_knock_rejects_double_knock_while_the_bar_is_moving);
  RUN_TEST(test_knock_needs_two_seconds_of_stillness);
  RUN_TEST(test_knock_refractory_and_stale_stream);
  RUN_TEST(test_knock_survives_one_sample_hole);
  RUN_TEST(test_knock_accepts_a_rise_over_several_samples_and_a_ringing_decay);
  RUN_TEST(test_knock_rejects_soft_long_and_lone_smeared_knocks);
  RUN_TEST(test_knock_clear_refractory_keeps_stillness);

  RUN_TEST(test_gestures_second_shake_soon_after_the_first_is_heard);
  RUN_TEST(test_gestures_one_long_shake_is_one_keep);
  RUN_TEST(test_gestures_swap_window_waits_for_a_shake_in_progress);
  RUN_TEST(test_gestures_second_double_knock_is_heard);
  RUN_TEST(test_elapsed_reads_a_later_stamp_as_not_yet);

  RUN_TEST(test_history_word_at_time);
  RUN_TEST(test_history_keeps_the_last_32_and_survives_millis_wrap);
  RUN_TEST(test_pick_paused_keeps_the_sentence_around_the_current_word);
  RUN_TEST(test_pick_playing_mid_sentence_keeps_that_sentence);
  RUN_TEST(test_pick_playing_in_first_three_words_keeps_previous);
  RUN_TEST(test_pick_first_sentence_has_no_previous);
  RUN_TEST(test_pick_anchor_is_onset_minus_350ms_at_300wpm);
  RUN_TEST(test_pick_anchor_and_time_rule_at_600wpm);
  RUN_TEST(test_pick_time_rule_uses_the_current_pass_after_a_replay);
  RUN_TEST(test_pick_time_rule_is_skipped_when_the_start_is_not_remembered);
  RUN_TEST(test_pick_scan_is_bounded_on_text_without_punctuation);
  RUN_TEST(test_pick_trims_overlong_sentences_around_the_anchor);
  RUN_TEST(test_pick_gesture_after_lifting_the_thumb_follows_playback);
  RUN_TEST(test_sentence_before_is_the_swap_target);

  RUN_TEST(test_guard_arming);
  RUN_TEST(test_guard_fourth_keep_inside_a_minute_is_dropped);
  RUN_TEST(test_guard_three_keeps_spread_out_are_fine);
  RUN_TEST(test_guard_duplicate_is_dropped);
  RUN_TEST(test_guard_swap_replaces_without_counting_as_a_keep);
  RUN_TEST(test_guard_failed_write_can_be_retried);
  RUN_TEST(test_rest_gate_makes_one_long_shake_one_keep);

  RUN_TEST(test_sanitize_strips_tabs_newlines_and_controls);
  RUN_TEST(test_sanitize_keeps_the_letters_stored_below_0x20);
  RUN_TEST(test_storage_table_matches_the_reader);
  RUN_TEST(test_tsv_round_trip_with_tabs_and_newlines);
  RUN_TEST(test_tsv_book_path_is_stored_byte_for_byte);
  RUN_TEST(test_tsv_clock_not_set_and_empty_chapter);
  RUN_TEST(test_tsv_encode_refuses_empty_text_and_small_buffers);
  RUN_TEST(test_tsv_parse_rejects_damaged_lines);
  RUN_TEST(test_line_reader_ignores_a_truncated_last_line);
  RUN_TEST(test_line_reader_chunks_crlf_long_lines_and_early_stop);
  RUN_TEST(test_line_reader_flush_hands_out_a_last_line_without_newline);
  RUN_TEST(test_markdown_is_utf8);
  RUN_TEST(test_markdown_block_and_header);
  RUN_TEST(test_quote_line_parsing);
  RUN_TEST(test_file_title_is_safe_for_fat);
  RUN_TEST(test_word_helpers);
  RUN_TEST(test_kept_note_names_the_sentence);
  RUN_TEST(test_quote_builder_joins_trims_and_never_overflows);

  RUN_TEST(test_return_near_jump_target);
  RUN_TEST(test_return_same_book_is_one_open);
  RUN_TEST(test_return_other_book_restores_destination_first);
  RUN_TEST(test_return_never_puts_an_old_place_over_a_newer_one);
  RUN_TEST(test_jump_plan_first_jump_and_demo_text);
  RUN_TEST(test_jump_plan_keeps_the_first_origin_while_peeking);
  RUN_TEST(test_jump_plan_starts_over_when_the_reader_has_moved_on);

  RUN_TEST(test_card_layout_picks_the_largest_scale_that_fits);
  RUN_TEST(test_card_layout_cuts_what_cannot_fit);
  RUN_TEST(test_shuffle_bag_shows_every_quote_before_any_repeat);
  RUN_TEST(test_spec_constants);
  return UNITY_END();
}
