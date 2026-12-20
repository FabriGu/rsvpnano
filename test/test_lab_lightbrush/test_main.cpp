// Host self-check for the Light Brush core (src/lab/lightbrush/core). The
// sweeps are simulated: a rate-about-vertical profile is turned into gyro
// samples in an arbitrarily mounted chip frame, fed to the tracker at the IMU
// rate, and the slit is "redrawn" under the same pacing rule the mode uses.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "lab/core/MotionMath.h"
#include "lab/core/Rng.h"
#include "lab/lightbrush/core/ArcMap.h"
#include "lab/lightbrush/core/ColumnPacer.h"
#include "lab/lightbrush/core/LightBrushTuning.h"
#include "lab/lightbrush/core/PaintPlan.h"
#include "lab/lightbrush/core/Patterns.h"
#include "lab/lightbrush/core/SlitLayout.h"
#include "lab/lightbrush/core/SweepTracker.h"
#include "lab/lightbrush/core/TextStrip.h"

using namespace lab::lightbrush;
using lab::core::Vec3;

namespace {

constexpr float kImuHz = 112.0f;           // what the loop is expected to deliver
constexpr int kHelloColumns = 29;          // "HELLO"
constexpr int kTwelveCharColumns = 71;     // the longest gyro-paced text

// --- Simulation ------------------------------------------------------------

struct Rot {
  float m[3][3];
};

Rot identityRot() { return Rot{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; }

// Rodrigues rotation about an arbitrary axis.
Rot axisAngle(Vec3 axis, float degrees) {
  const Vec3 u = lab::core::normalized(axis);
  const float a = degrees * kDegToRad;
  const float c = std::cos(a);
  const float s = std::sin(a);
  const float t = 1.0f - c;
  return Rot{{{c + u.x * u.x * t, u.x * u.y * t - u.z * s, u.x * u.z * t + u.y * s},
              {u.y * u.x * t + u.z * s, c + u.y * u.y * t, u.y * u.z * t - u.x * s},
              {u.z * u.x * t - u.y * s, u.z * u.y * t + u.x * s, c + u.z * u.z * t}}};
}

Vec3 rotate(const Rot &r, const Vec3 &v) {
  return Vec3{r.m[0][0] * v.x + r.m[0][1] * v.y + r.m[0][2] * v.z,
              r.m[1][0] * v.x + r.m[1][1] * v.y + r.m[1][2] * v.z,
              r.m[2][0] * v.x + r.m[2][1] * v.y + r.m[2][2] * v.z};
}

using RateFn = std::function<float(float)>;  // seconds -> dps about the vertical

struct SimOptions {
  float sampleHz = kImuHz;
  Vec3 chipBias;                  // gyro offset in the chip frame
  bool biasKnown = true;          // false: the tracker is told the bias is zero
  Rot mount = identityRot();      // world -> chip frame
  uint32_t flushUs = 4000;        // pretend redraw time
  float jitter = 0.0f;            // 0..1: sample spacing varies by this share either way
  float maxSeconds = 40.0f;
};

struct SimEvent {
  uint32_t tUs;
  SlitCommand command;
};

struct SimResult {
  std::vector<int> lit;           // column of every lit redraw, in order
  std::vector<SimEvent> events;   // every redraw
  std::vector<uint32_t> sampleUs;
  std::vector<bool> slitLit;      // what the slit showed after each sample
  std::vector<int> slitColumn;
  std::vector<float> yaw;         // tracker yaw after each sample
  uint32_t startUs = 0;           // first sample at which the tracker was painting
  bool started = false;
  SweepState state = SweepState::Idle;
  SweepStats stats;
};

const Vec3 kWorldDown{0.0f, 0.0f, 1.0f};

SimResult simulate(const RateFn &rate, const SweepParams &params, const SimOptions &options = SimOptions()) {
  SimResult result;
  SweepTracker tracker;
  ColumnPacer pacer;
  pacer.reset();
  const Vec3 gravity = rotate(options.mount, kWorldDown);
  tracker.beginGyro(params, options.biasKnown ? options.chipBias : Vec3{}, gravity, 0);

  SlitCommand onSlit;
  lab::core::Rng rng(0xB0A7u);
  double clockUs = 0.0;
  for (uint32_t i = 0;; ++i) {
    // An uneven loop: each sample lands early or late by up to `jitter`.
    const uint32_t tUs = static_cast<uint32_t>(clockUs);
    clockUs += (1e6 / options.sampleHz) * (1.0 + static_cast<double>(options.jitter * rng.bipolar()));
    const float tSec = static_cast<float>(tUs) * 1e-6f;
    const Vec3 spin = rotate(options.mount, Vec3{0.0f, 0.0f, rate(tSec)});
    tracker.feedGyro(spin.x + options.chipBias.x, spin.y + options.chipBias.y, spin.z + options.chipBias.z, tUs);
    tracker.tick(tUs);
    if (tracker.painting() && !result.started) {
      result.started = true;
      result.startUs = tUs;
    }

    const SlitCommand command = tracker.command();
    if (command != onSlit && pacer.due(tUs)) {
      result.events.push_back(SimEvent{tUs, command});
      if (command.lit) {
        result.lit.push_back(command.column);
      }
      tracker.noteShown(command);
      pacer.shown(tUs, options.flushUs);
      onSlit = command;
    }
    result.sampleUs.push_back(tUs);
    result.slitLit.push_back(onSlit.lit);
    result.slitColumn.push_back(onSlit.column);
    result.yaw.push_back(tracker.yawDeg());

    if (tracker.finished() || tSec > options.maxSeconds) {
      break;
    }
  }
  result.state = tracker.state();
  result.stats = tracker.stats();
  return result;
}

SweepParams paramsFor(int columns, float sweepDeg = kSweepDegDefault) {
  SweepParams params;
  params.columns = columns;
  params.sweepDeg = sweepDeg;
  return params;
}

// Rest for 0.2 s, then a steady rate.
RateFn steady(float dps) {
  return [dps](float t) { return t < 0.2f ? 0.0f : dps; };
}

// The uneven swing from the spec: 20 -> 90 -> 30 dps.
float unevenRate(float t) {
  if (t < 0.2f) {
    return 0.0f;
  }
  if (t < 0.9f) {
    return 20.0f + 70.0f * (t - 0.2f) / 0.7f;
  }
  if (t < 1.6f) {
    return 90.0f - 60.0f * (t - 0.9f) / 0.7f;
  }
  return 30.0f;
}

// True angle turned by time t (fine-step integration of the profile).
float angleAt(const RateFn &rate, float t) {
  const float step = 0.0002f;
  double angle = 0.0;
  for (float at = 0.0f; at < t; at += step) {
    angle += static_cast<double>(rate(at + 0.5f * step)) * step;
  }
  return static_cast<float>(angle);
}

void assertInOrderOnce(const std::vector<int> &lit, int columns, bool reversed = false) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(columns, static_cast<int>(lit.size()), "every column must be shown exactly once");
  for (int i = 0; i < columns; ++i) {
    TEST_ASSERT_EQUAL_INT(reversed ? columns - 1 - i : i, lit[static_cast<size_t>(i)]);
  }
}

// A stand-in for DisplayManager::tinyGlyphRows with the same two glyphs.
bool testGlyphs(char c, uint8_t rows[kStripRows]) {
  static const uint8_t kH[kStripRows] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
  static const uint8_t kI[kStripRows] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
  static const uint8_t kBlock[kStripRows] = {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F};
  static const uint8_t kSpace[kStripRows] = {};
  const uint8_t *found = c == 'H' ? kH : (c == 'I' ? kI : (c == ' ' ? kSpace : kBlock));
  std::memcpy(rows, found, kStripRows);
  return c == 'H' || c == 'I' || c == ' ';
}

bool stripsEqual(const Strip &a, const Strip &b) {
  return a.columns == b.columns && std::memcmp(a.cells, b.cells, sizeof(a.cells)) == 0;
}

// Writes a strip as a PPM (8 px per cell) into LAB_ARTIFACT_DIR, if set.
void writeArtifact(const char *name, const Strip &strip) {
  const char *dir = std::getenv("LAB_ARTIFACT_DIR");
  if (dir == nullptr || dir[0] == '\0') {
    return;
  }
  const std::string path = std::string(dir) + "/" + name;
  std::FILE *file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    std::printf("[lightbrush-test] could not write %s\n", path.c_str());
    return;
  }
  const int scale = 8;
  std::fprintf(file, "P6\n%d %d\n255\n", strip.columns * scale, kStripRows * scale);
  for (int y = 0; y < kStripRows * scale; ++y) {
    for (int x = 0; x < strip.columns * scale; ++x) {
      const uint16_t c = strip.cells[x / scale][y / scale];
      const unsigned char rgb[3] = {static_cast<unsigned char>(((c >> 11) & 0x1F) * 255 / 31),
                                    static_cast<unsigned char>(((c >> 5) & 0x3F) * 255 / 63),
                                    static_cast<unsigned char>((c & 0x1F) * 255 / 31)};
      std::fwrite(rgb, 1, 3, file);
    }
  }
  std::fclose(file);
  std::printf("[lightbrush-test] wrote %s\n", path.c_str());
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- Sweeps ----------------------------------------------------------------

void test_constant_sweep_shows_every_column_once_in_order() {
  const SimResult result = simulate(steady(45.0f), paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  assertInOrderOnce(result.lit, kTwelveCharColumns);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns, result.stats.columnsShown);
  TEST_ASSERT_EQUAL_INT(1, result.stats.direction);
  // 70 degrees at 45 dps is about 1.56 s.
  TEST_ASSERT_UINT32_WITHIN(120, 1556, result.stats.durationMs);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 70.0f, result.stats.sweptDeg);
}

void test_uneven_sweep_shows_every_column_once_in_order() {
  const SimResult result = simulate(unevenRate, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  assertInOrderOnce(result.lit, kHelloColumns);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, result.stats.columnsShown);
}

void test_wide_sweep_is_covered_too() {
  const SimResult result = simulate(steady(50.0f), paramsFor(kHelloColumns, kSweepDegWide));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  assertInOrderOnce(result.lit, kHelloColumns);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 90.0f, result.stats.sweptDeg);
}

void test_other_direction_latches_and_starts_at_column_zero() {
  const SimResult result = simulate(steady(-45.0f), paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  TEST_ASSERT_EQUAL_INT(-1, result.stats.direction);
  assertInOrderOnce(result.lit, kHelloColumns);

  SweepParams mirrored = paramsFor(kHelloColumns);
  mirrored.mirror = true;
  const SimResult flipped = simulate(steady(-45.0f), mirrored);
  TEST_ASSERT_EQUAL(SweepState::Completed, flipped.state);
  assertInOrderOnce(flipped.lit, kHelloColumns, true);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, flipped.stats.columnsShown);

  // Mirror is about column order only; it does not depend on the direction.
  const SimResult forwardMirrored = simulate(steady(45.0f), mirrored);
  assertInOrderOnce(forwardMirrored.lit, kHelloColumns, true);
}

void test_pause_gates_to_black_and_return_swing_paints_nothing() {
  // Forward 0.2-0.9 s, pause 0.9-1.2 s, forward 1.2-1.6 s, swing back
  // 1.6-2.0 s, then forward again to the end.
  const RateFn profile = [](float t) {
    if (t < 0.2f) return 0.0f;
    if (t < 0.9f) return 45.0f;
    if (t < 1.2f) return 0.0f;
    if (t < 1.6f) return 45.0f;
    if (t < 2.0f) return -45.0f;
    return 45.0f;
  };
  const SimResult result = simulate(profile, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);

  int beforePause = -1;
  int afterPause = -1;
  bool darkInPause = false;
  int highestBeforeReturn = -1;
  for (size_t i = 0; i < result.sampleUs.size(); ++i) {
    const float t = static_cast<float>(result.sampleUs[i]) * 1e-6f;
    const bool lit = result.slitLit[i];
    if (lit && t < 0.9f) {
      beforePause = result.slitColumn[i];
    }
    // One redraw period after the rate drops the slit must be black.
    if (t > 0.94f && t < 1.2f) {
      TEST_ASSERT_FALSE_MESSAGE(lit, "slit lit during the pause");
      darkInPause = true;
    }
    if (lit && t >= 1.2f && afterPause < 0) {
      afterPause = result.slitColumn[i];
    }
    if (lit && t < 1.6f) {
      highestBeforeReturn = result.slitColumn[i];
    }
    if (t > 1.64f && t < 2.0f) {
      TEST_ASSERT_FALSE_MESSAGE(lit, "slit lit on the return swing");
    }
    // Coming forward again over ground already painted stays dark too.
    if (lit && t >= 2.0f) {
      TEST_ASSERT_TRUE(result.slitColumn[i] >= highestBeforeReturn);
    }
  }
  TEST_ASSERT_TRUE(darkInPause);
  TEST_ASSERT_TRUE(beforePause > 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(beforePause, afterPause, "the sweep must resume at the column it paused on");

  // Nothing out of order, nothing skipped: a column may be relit after a
  // pause, but only the same one.
  int expected = 0;
  for (int column : result.lit) {
    TEST_ASSERT_TRUE(column == expected || column == expected - 1);
    if (column == expected) {
      ++expected;
    }
  }
  TEST_ASSERT_EQUAL_INT(kHelloColumns, expected);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, result.stats.columnsShown);
}

void test_hand_tremor_does_not_flicker_or_reorder() {
  // 45 dps with +/-8 dps of sample-to-sample tremor on top. The lead moves
  // with the measured rate, so the angle wobbles; the slit must not blink.
  const RateFn profile = [](float t) {
    if (t < 0.2f) return 0.0f;
    const int sample = static_cast<int>(t * kImuHz + 0.5f);
    return 45.0f + (sample % 2 == 0 ? 8.0f : -8.0f);
  };
  const SimResult result = simulate(profile, paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  assertInOrderOnce(result.lit, kTwelveCharColumns);
  // The only dark redraw allowed is the one that ends the pass.
  for (size_t i = 0; i + 1 < result.events.size(); ++i) {
    TEST_ASSERT_TRUE_MESSAGE(result.events[i].command.lit, "the slit went dark in the middle of a steady sweep");
  }

  // Tremor at the end of a short sweep does not keep the pass open either.
  const RateFn shortSweep = [](float t) {
    if (t < 0.2f) return 0.0f;
    const int sample = static_cast<int>(t * kImuHz + 0.5f);
    const float tremor = sample % 2 == 0 ? 7.0f : -7.0f;  // over kStallRateDps, zero mean
    return (t < 1.05f ? 45.0f : 0.0f) + tremor;
  };
  const SimResult stalled = simulate(shortSweep, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::Stalled, stalled.state);
  TEST_ASSERT_TRUE(stalled.stats.durationMs < 1600);
}

void test_uneven_loop_timing_still_covers_every_column() {
  // The main loop does not deliver samples on a grid: 90 Hz on average, each
  // gap anywhere from about 4 to 18 ms, and a slow 9 ms redraw (the wide slit).
  SimOptions options;
  options.sampleHz = 90.0f;
  options.jitter = 0.6f;
  options.flushUs = 9000;
  const SimResult steadyHand = simulate(steady(45.0f), paramsFor(kHelloColumns), options);
  TEST_ASSERT_EQUAL(SweepState::Completed, steadyHand.state);
  assertInOrderOnce(steadyHand.lit, kHelloColumns);
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 70.0f, steadyHand.stats.sweptDeg);

  const SimResult unevenHand = simulate(unevenRate, paramsFor(kHelloColumns), options);
  TEST_ASSERT_EQUAL(SweepState::Completed, unevenHand.state);
  assertInOrderOnce(unevenHand.lit, kHelloColumns);

  // The angle is integrated with the real time between samples, so the pass
  // takes as long as a 70 degree sweep at 45 dps takes, grid or no grid.
  TEST_ASSERT_UINT32_WITHIN(150, 1556, steadyHand.stats.durationMs);
}

void test_too_fast_sweep_skips_columns_and_never_queues() {
  // 71 columns at 160 dps is far beyond 60 columns per second.
  const SimResult result = simulate(steady(160.0f), paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  TEST_ASSERT_TRUE(result.stats.columnsShown < kTwelveCharColumns);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(result.lit.size()), result.stats.columnsShown);
  for (size_t i = 1; i < result.lit.size(); ++i) {
    TEST_ASSERT_TRUE_MESSAGE(result.lit[i] > result.lit[i - 1], "columns must only move forward");
  }
  // Redraws respect the cap.
  for (size_t i = 1; i < result.events.size(); ++i) {
    TEST_ASSERT_TRUE(result.events[i].tUs - result.events[i - 1].tUs >= kMinColumnPeriodUs);
  }
  // It took as long as the sweep, not as long as 71 queued columns would.
  TEST_ASSERT_TRUE(result.stats.durationMs < 600);
}

void test_lead_keeps_columns_where_the_light_lands() {
  // The light of a redraw reaches the photo kLatencyMs after the sample it was
  // computed from. Measured from the same origin the tracker uses, the bar
  // must then be over the column that was drawn.
  const RateFn profile = unevenRate;
  const SimResult result = simulate(profile, paramsFor(kTwelveCharColumns));
  TEST_ASSERT_TRUE(result.started);
  const float latency = kLatencyMs / 1000.0f;
  const float origin = angleAt(profile, static_cast<float>(result.startUs) * 1e-6f + latency);
  int checked = 0;
  for (const SimEvent &event : result.events) {
    if (!event.command.lit) {
      continue;
    }
    const float seen = angleAt(profile, static_cast<float>(event.tUs) * 1e-6f + latency) - origin;
    const int expected = arcColumn(seen, kSweepDegDefault, kTwelveCharColumns);
    TEST_ASSERT_INT_WITHIN(1, expected, event.command.column);
    ++checked;
  }
  TEST_ASSERT_TRUE(checked > 20);
}

// --- Bias, mounting, holes -------------------------------------------------

void test_constant_bias_produces_no_column_advance_while_still() {
  // The countdown measures the bias from a still bar...
  StillnessWindow window;
  window.reset(kBiasWindowMs);
  for (uint32_t tMs = 0; tMs <= 700; tMs += 9) {
    const float jitter = (tMs % 18 == 0) ? 0.05f : -0.05f;
    window.feed(3.0f + jitter, 3.0f - jitter, 3.0f + jitter, tMs);
  }
  TEST_ASSERT_TRUE(window.still());
  const Vec3 bias = window.mean();
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 3.0f, bias.x);
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 3.0f, bias.y);
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 3.0f, bias.z);

  // ...and with it a still bar never starts a pass: READY simply times out.
  SimOptions options;
  options.chipBias = bias;
  options.mount = axisAngle(Vec3{1.0f, 1.0f, 0.2f}, 40.0f);
  const SimResult waiting = simulate([](float) { return 0.0f; }, paramsFor(kHelloColumns), options);
  TEST_ASSERT_EQUAL(SweepState::TimedOut, waiting.state);
  TEST_ASSERT_FALSE(waiting.started);
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(waiting.lit.size()));

  // Once painting, holding still for half a second moves nothing either.
  const RateFn profile = [](float t) { return (t < 0.2f || (t >= 0.6f && t < 1.1f)) ? 0.0f : 45.0f; };
  const SimResult paused = simulate(profile, paramsFor(kHelloColumns), options);
  float yawAtPauseStart = 0.0f;
  float yawAtPauseEnd = 0.0f;
  for (size_t i = 0; i < paused.sampleUs.size(); ++i) {
    const float t = static_cast<float>(paused.sampleUs[i]) * 1e-6f;
    if (t < 0.62f) {
      yawAtPauseStart = paused.yaw[i];
    }
    if (t < 1.09f) {
      yawAtPauseEnd = paused.yaw[i];
    }
  }
  TEST_ASSERT_TRUE(yawAtPauseStart > 5.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, yawAtPauseStart, yawAtPauseEnd);
  assertInOrderOnce(paused.lit, kHelloColumns);
}

void test_stillness_window_refuses_motion_and_holes() {
  StillnessWindow window;
  window.reset(kBiasWindowMs);
  TEST_ASSERT_FALSE(window.still());  // empty

  // Not enough history yet.
  for (uint32_t tMs = 0; tMs <= 300; tMs += 9) {
    window.feed(0.2f, -0.1f, 0.4f, tMs);
  }
  TEST_ASSERT_FALSE(window.still());

  // A turn that is still speeding up is not stillness, however long it lasts
  // and however gentle: its mean is not a bias. The spread alone would let
  // this one through; the drift between the two halves does not.
  window.reset(kBiasWindowMs);
  for (uint32_t tMs = 0; tMs <= 1500; tMs += 9) {
    window.feed(0.0f, 0.004f * static_cast<float>(tMs), 0.0f, tMs);
  }
  TEST_ASSERT_FALSE(window.still());
  TEST_ASSERT_TRUE(window.spreadDps() < kBiasMaxSpreadDps);
  TEST_ASSERT_TRUE(window.driftDps() > kBiasMaxDriftDps);

  // Settling down afterwards is accepted once the motion has left the window.
  for (uint32_t tMs = 1509; tMs <= 2300; tMs += 9) {
    window.feed(0.0f, 6.0f, 0.0f, tMs);
  }
  TEST_ASSERT_TRUE(window.still());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 6.0f, window.mean().y);

  // A hole in the samples starts the window over.
  window.feed(0.0f, 6.0f, 0.0f, 2300 + 200);
  TEST_ASSERT_FALSE(window.still());
  TEST_ASSERT_EQUAL_INT(1, window.count());

  // The one second window used before a repeat take fits in the ring.
  window.reset(kRearmStillMs);
  for (uint32_t tMs = 0; tMs <= 1100; tMs += 8) {
    window.feed(1.0f, 1.0f, 1.0f, tMs);
  }
  TEST_ASSERT_TRUE(window.still());
  TEST_ASSERT_TRUE(window.count() < StillnessWindow::kCapacity);
}

void test_hand_held_tremor_still_yields_a_bias() {
  // A free hand: 9 Hz tremor of +/-2 dps on every axis, on top of sensor noise
  // and a real bias. The bar is not motionless, but its mean is the bias.
  const Vec3 bias{3.0f, -1.5f, 0.8f};
  lab::core::Rng rng(0x51E1u);
  StillnessWindow window;
  window.reset(kBiasWindowMs);
  int stillChecks = 0;
  for (uint32_t tMs = 0; tMs <= 3000; tMs += 9) {
    const float phase = 6.2831853f * 9.0f * static_cast<float>(tMs) / 1000.0f;
    window.feed(bias.x + 2.0f * std::sin(phase) + 0.4f * rng.bipolar(),
                bias.y + 2.0f * std::sin(phase + 1.0f) + 0.4f * rng.bipolar(),
                bias.z + 2.0f * std::sin(phase + 2.0f) + 0.4f * rng.bipolar(), tMs);
    if (tMs < kBiasWindowMs || !window.still()) {
      continue;
    }
    ++stillChecks;
    const Vec3 mean = window.mean();
    TEST_ASSERT_FLOAT_WITHIN(0.4f, bias.x, mean.x);
    TEST_ASSERT_FLOAT_WITHIN(0.4f, bias.y, mean.y);
    TEST_ASSERT_FLOAT_WITHIN(0.4f, bias.z, mean.z);
  }
  // Accepted on most loops, so the countdown's last 600 ms is enough.
  TEST_ASSERT_TRUE(stillChecks > 200);
  TEST_ASSERT_TRUE(window.spreadDps() > 1.5f);  // the limit this replaced

  // Waving the bar about is still refused.
  window.reset(kBiasWindowMs);
  for (uint32_t tMs = 0; tMs <= 1200; tMs += 9) {
    const float phase = 6.2831853f * 3.0f * static_cast<float>(tMs) / 1000.0f;
    window.feed(0.0f, 8.0f * std::sin(phase), 0.0f, tMs);
    TEST_ASSERT_FALSE(window.still());
  }

  // So is a bar that is still coming to rest: 6 dps decaying to nothing has a
  // small spread but a mean that is not the bias.
  window.reset(kBiasWindowMs);
  for (uint32_t tMs = 0; tMs <= 600; tMs += 9) {
    window.feed(5.5f - 5.5f * static_cast<float>(tMs) / 600.0f, 0.0f, 0.0f, tMs);
  }
  TEST_ASSERT_TRUE(window.spreadDps() <= kBiasMaxSpreadDps);
  TEST_ASSERT_FALSE(window.still());
}

void test_mount_rotation_does_not_change_yaw() {
  SimOptions flat;
  SimOptions tilted;
  tilted.mount = axisAngle(Vec3{1.0f, 2.0f, 3.0f}, 67.0f);
  tilted.chipBias = Vec3{-2.0f, 0.7f, 1.3f};
  const SimResult a = simulate(unevenRate, paramsFor(kHelloColumns), flat);
  const SimResult b = simulate(unevenRate, paramsFor(kHelloColumns), tilted);
  TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(a.yaw.size()), static_cast<uint32_t>(b.yaw.size()));
  for (size_t i = 0; i < a.yaw.size(); ++i) {
    TEST_ASSERT_FLOAT_WITHIN(0.01f, a.yaw[i], b.yaw[i]);
  }
  TEST_ASSERT_TRUE(a.lit == b.lit);
  assertInOrderOnce(b.lit, kHelloColumns);

  // Turning about a horizontal axis (tipping the bar over) is not yaw.
  SweepTracker tracker;
  const Vec3 gravity = rotate(tilted.mount, kWorldDown);
  tracker.beginGyro(paramsFor(kHelloColumns), Vec3{}, gravity, 0);
  const Vec3 tip = rotate(tilted.mount, Vec3{80.0f, 0.0f, 0.0f});
  for (uint32_t tUs = 0; tUs < 1000000; tUs += 9000) {
    tracker.feedGyro(tip.x, tip.y, tip.z, tUs);
  }
  TEST_ASSERT_TRUE(tracker.waiting());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, tracker.yawRateDps());
}

void test_long_sample_gap_is_skipped_not_integrated() {
  SweepTracker tracker;
  tracker.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, 0);
  uint32_t tUs = 0;
  for (int i = 0; i < 20; ++i, tUs += 9000) {
    tracker.feedGyro(0.0f, 0.0f, 45.0f, tUs);
  }
  TEST_ASSERT_TRUE(tracker.painting());
  const float before = tracker.yawDeg();
  TEST_ASSERT_TRUE(before > 1.0f);

  tUs += 120000 - 9000;  // 120 ms after the previous sample
  tracker.feedGyro(0.0f, 0.0f, 45.0f, tUs);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, before, tracker.yawDeg());

  tUs += 9000;  // the next ordinary step counts again
  tracker.feedGyro(0.0f, 0.0f, 45.0f, tUs);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, before + 45.0f * 0.009f, tracker.yawDeg());

  // A hole also restarts the 50 ms start hold: two fast samples either side
  // of a gap are not a sweep.
  SweepTracker waiting;
  waiting.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, 0);
  waiting.feedGyro(0.0f, 0.0f, 45.0f, 0);
  waiting.feedGyro(0.0f, 0.0f, 45.0f, 120000);
  TEST_ASSERT_TRUE(waiting.waiting());
}

// --- Ends of a pass --------------------------------------------------------

void test_stall_ends_the_pass_and_reports_coverage() {
  // Half a sweep, then the bar stops.
  const RateFn profile = [](float t) { return (t < 0.2f || t > 1.05f) ? 0.0f : 45.0f; };
  const SimResult result = simulate(profile, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::Stalled, result.state);
  TEST_ASSERT_TRUE(result.stats.columnsShown >= kHelloColumns * 3 / 10);
  TEST_ASSERT_TRUE(result.stats.columnsShown < kHelloColumns);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, result.stats.columns);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(result.lit.size()), result.stats.columnsShown);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 36.0f, result.stats.sweptDeg);
  // Painting began at about 0.25 s and the bar stopped at 1.05 s. The 600 ms
  // it then took to call that a stall is not part of the sweep.
  TEST_ASSERT_UINT32_WITHIN(40, 800, result.stats.durationMs);
  TEST_ASSERT_TRUE(result.sampleUs.back() / 1000 >= 1050 + kStallMs - 80);
  TEST_ASSERT_FALSE(result.slitLit.back());

  // Every column the sweep went over was shown: the advice is to sweep
  // further, not slower.
  TEST_ASSERT_EQUAL_INT(result.stats.columnsShown, result.stats.columnsPassed);
  TEST_ASSERT_EQUAL(SweepHint::Wider, sweepHint(result.stats));
}

void test_hint_tells_a_short_sweep_from_a_fast_one() {
  // A full, unhurried sweep needs no advice.
  const SimResult good = simulate(steady(45.0f), paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, good.state);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns, good.stats.columnsPassed);
  TEST_ASSERT_EQUAL(SweepHint::None, sweepHint(good.stats));

  // 70 degrees in under half a second: the display cannot show 71 columns.
  const SimResult fast = simulate(steady(180.0f), paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Completed, fast.state);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns, fast.stats.columnsPassed);
  TEST_ASSERT_TRUE(fast.stats.columnsShown < kTwelveCharColumns * 9 / 10);
  TEST_ASSERT_EQUAL(SweepHint::Slower, sweepHint(fast.stats));

  // 50 of the 70 degrees at a comfortable 40 dps, then a stop.
  const RateFn shortProfile = [](float t) { return (t < 0.2f || t > 1.45f) ? 0.0f : 40.0f; };
  const SimResult shortSweep = simulate(shortProfile, paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Stalled, shortSweep.state);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 50.0f, shortSweep.stats.sweptDeg);
  TEST_ASSERT_TRUE(shortSweep.stats.columnsPassed < kTwelveCharColumns * 9 / 10);
  TEST_ASSERT_EQUAL_INT(shortSweep.stats.columnsPassed, shortSweep.stats.columnsShown);
  TEST_ASSERT_EQUAL(SweepHint::Wider, sweepHint(shortSweep.stats));

  // Short AND skipping columns: speed is the thing to fix first.
  const RateFn shortFast = [](float t) { return (t < 0.2f || t > 0.45f) ? 0.0f : 180.0f; };
  const SimResult both = simulate(shortFast, paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL(SweepState::Stalled, both.state);
  TEST_ASSERT_EQUAL(SweepHint::Slower, sweepHint(both.stats));

  // Nothing painted, nothing to say; and the clock paces a timed pass.
  const SimResult none = simulate([](float) { return 0.0f; }, paramsFor(kTwelveCharColumns));
  TEST_ASSERT_EQUAL_INT(0, none.stats.columnsPassed);
  SweepStats timed;
  timed.timed = true;
  timed.columns = 143;
  timed.columnsPassed = 143;
  timed.columnsShown = 100;
  TEST_ASSERT_EQUAL(SweepHint::None, sweepHint(timed));
}

void test_no_sweep_times_out() {
  const SimResult result = simulate([](float) { return 0.0f; }, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::TimedOut, result.state);
  TEST_ASSERT_EQUAL_INT(0, result.stats.columnsShown);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, result.stats.columns);
  TEST_ASSERT_UINT32_WITHIN(20, kArmTimeoutMs, result.sampleUs.back() / 1000);

  // Slow drifting about (under the start rate) does not start a pass either.
  const SimResult drifting = simulate([](float) { return 15.0f; }, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::TimedOut, drifting.state);
}

void test_twitch_is_a_false_start_not_a_pass() {
  // A 150 ms twitch (a grip adjustment), then nothing.
  const RateFn profile = [](float t) { return (t >= 0.2f && t < 0.35f) ? 40.0f : 0.0f; };
  const SimResult result = simulate(profile, paramsFor(kHelloColumns));
  TEST_ASSERT_EQUAL(SweepState::FalseStart, result.state);
  TEST_ASSERT_TRUE(result.stats.columnsShown < kHelloColumns * 3 / 10);

  // A blip shorter than the start hold does not start painting at all.
  const RateFn blip = [](float t) { return (t >= 0.2f && t < 0.23f) ? 60.0f : 0.0f; };
  const SimResult ignored = simulate(blip, paramsFor(kHelloColumns));
  TEST_ASSERT_FALSE(ignored.started);
  TEST_ASSERT_EQUAL(SweepState::TimedOut, ignored.state);
}

void test_false_starts_do_not_extend_the_arm_timeout() {
  // READY at t = 0. A twitch every 5 s is a false start each time; the mode
  // then waits again from the ORIGINAL ready time, so the bar still gives up
  // 15 s after READY instead of staying armed for as long as it is jolted.
  const uint32_t readyUs = 1000;
  const uint32_t stepUs = 9000;
  SweepTracker tracker;
  tracker.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, readyUs);
  int falseStarts = 0;
  uint32_t tUs = readyUs;
  for (; tUs < readyUs + 40u * 1000000u; tUs += stepUs) {
    const uint32_t sinceReadyMs = (tUs - readyUs) / 1000;
    const bool twitch = sinceReadyMs % 5000 >= 4000 && sinceReadyMs % 5000 < 4150;
    tracker.feedGyro(0.0f, 0.0f, twitch ? 40.0f : 0.0f, tUs);
    tracker.tick(tUs);
    if (tracker.state() == SweepState::FalseStart) {
      ++falseStarts;
      tracker.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, readyUs);  // what the mode does
      continue;
    }
    if (tracker.finished()) {
      break;
    }
  }
  TEST_ASSERT_EQUAL(SweepState::TimedOut, tracker.state());
  TEST_ASSERT_EQUAL_INT(3, falseStarts);  // at 4, 9 and 14 s
  // The third false start is called at about 14.75 s; the timeout follows at
  // 15 s, not at 29.75 s.
  TEST_ASSERT_UINT32_WITHIN(50, kArmTimeoutMs, (tUs - readyUs) / 1000);

  // A real sweep after a false start still paints from column 0.
  SweepTracker again;
  again.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, readyUs);
  for (tUs = readyUs; !again.finished(); tUs += stepUs) {
    again.feedGyro(0.0f, 0.0f, (tUs - readyUs) / 1000 < 150 ? 40.0f : 0.0f, tUs);
    again.tick(tUs);
  }
  TEST_ASSERT_EQUAL(SweepState::FalseStart, again.state());
  again.beginGyro(paramsFor(kHelloColumns), Vec3{}, kWorldDown, readyUs);
  TEST_ASSERT_TRUE(again.waiting());
  TEST_ASSERT_EQUAL_INT(0, again.stats().columnsPassed);
  const uint32_t resumeUs = tUs;
  for (; !again.finished() && tUs < resumeUs + 5000000u; tUs += stepUs) {
    again.feedGyro(0.0f, 0.0f, 45.0f, tUs);
    again.tick(tUs);
    again.noteShown(again.command());
  }
  TEST_ASSERT_EQUAL(SweepState::Completed, again.state());
  TEST_ASSERT_EQUAL_INT(kHelloColumns, again.stats().columnsPassed);
}

void test_repeat_take_ignores_the_return_swing() {
  // After a pass the bar swings back (negative) and then forward again. With
  // the first pass's direction required, only the forward sweep paints.
  const RateFn profile = [](float t) {
    if (t < 0.2f) return 0.0f;
    if (t < 1.6f) return -50.0f;   // carrying the bar back to the start side
    if (t < 2.4f) return 0.0f;
    return 45.0f;
  };
  SweepParams params = paramsFor(kHelloColumns);
  params.requiredDirection = 1;
  const SimResult result = simulate(profile, params);
  TEST_ASSERT_EQUAL(SweepState::Completed, result.state);
  TEST_ASSERT_TRUE(result.startUs > 2400000);
  TEST_ASSERT_EQUAL_INT(1, result.stats.direction);
  assertInOrderOnce(result.lit, kHelloColumns);
}

void test_timed_pace_walks_the_columns() {
  SweepTracker tracker;
  SweepParams params = paramsFor(kTwelveCharColumns);
  tracker.beginTimed(params, kTimedShortMs, 5000);
  TEST_ASSERT_TRUE(tracker.painting());

  TEST_ASSERT_EQUAL_INT(0, tracker.command().column);
  tracker.tick(5000 + 1500000);  // half way
  TEST_ASSERT_TRUE(tracker.command().lit);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns / 2, tracker.command().column);

  // At loop rate every column is shown once, in order, with the same pacing.
  SweepTracker loop;
  ColumnPacer pacer;
  pacer.reset();
  loop.beginTimed(params, kTimedShortMs, 0);
  std::vector<int> lit;
  SlitCommand onSlit;
  for (uint32_t tUs = 0; !loop.finished(); tUs += 2000) {
    loop.feedGyro(500.0f, 500.0f, 500.0f, tUs);  // the IMU plays no part
    loop.tick(tUs);
    const SlitCommand command = loop.command();
    if (command != onSlit && pacer.due(tUs)) {
      if (command.lit) {
        lit.push_back(command.column);
      }
      loop.noteShown(command);
      pacer.shown(tUs, 4000);
      onSlit = command;
    }
  }
  TEST_ASSERT_EQUAL(SweepState::Completed, loop.state());
  assertInOrderOnce(lit, kTwelveCharColumns);
  const SweepStats stats = loop.stats();
  TEST_ASSERT_TRUE(stats.timed);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns, stats.columnsShown);
  TEST_ASSERT_UINT32_WITHIN(5, kTimedShortMs, stats.durationMs);

  // Mirrored, the last column comes first.
  params.mirror = true;
  SweepTracker mirrored;
  mirrored.beginTimed(params, kTimedLongMs, 0);
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns - 1, mirrored.command().column);

  // The longest text at the slowest pace stays under the redraw cap.
  TEST_ASSERT_TRUE(textColumns(kMaxTextChars) * 1000u / kTimedLongMs < kMaxColumnsPerSec);
  TEST_ASSERT_TRUE(kPatternColumns * 1000u / kTimedShortMs < kMaxColumnsPerSec);
}

void test_column_pacer_caps_rate_and_follows_flush_time() {
  ColumnPacer pacer;
  pacer.reset();
  TEST_ASSERT_TRUE(pacer.due(123));  // nothing drawn yet
  pacer.shown(1000, 4000);
  TEST_ASSERT_EQUAL_UINT32(kMinColumnPeriodUs, pacer.periodUs());
  TEST_ASSERT_FALSE(pacer.due(1000 + kMinColumnPeriodUs - 1));
  TEST_ASSERT_TRUE(pacer.due(1000 + kMinColumnPeriodUs));

  // A panel slower than the cap sets the pace instead.
  pacer.shown(50000, 30000);
  TEST_ASSERT_EQUAL_UINT32(30000, pacer.periodUs());
  TEST_ASSERT_FALSE(pacer.due(50000 + 29999));
  TEST_ASSERT_TRUE(pacer.due(50000 + 30000));

  // micros() wrapping does not stall it.
  pacer.shown(0xFFFFF000u, 4000);
  TEST_ASSERT_FALSE(pacer.due(0xFFFFF000u + 100));
  TEST_ASSERT_TRUE(pacer.due(0xFFFFF000u + kMinColumnPeriodUs + 10));
}

// --- Arc map ---------------------------------------------------------------

void test_arc_map_is_monotonic_bounded_and_symmetric() {
  const float sweeps[] = {kSweepDegDefault, kSweepDegWide};
  const int counts[] = {kHelloColumns, kTwelveCharColumns, kPatternColumns, 1};
  for (float sweep : sweeps) {
    for (int columns : counts) {
      TEST_ASSERT_EQUAL_INT(0, arcColumn(0.0f, sweep, columns));
      TEST_ASSERT_EQUAL_INT(columns - 1, arcColumn(sweep, sweep, columns));
      TEST_ASSERT_EQUAL_INT(0, arcColumn(-5.0f, sweep, columns));
      TEST_ASSERT_EQUAL_INT(columns - 1, arcColumn(sweep + 30.0f, sweep, columns));

      int previous = 0;
      for (float theta = 0.0f; theta <= sweep; theta += 0.05f) {
        const int column = arcColumn(theta, sweep, columns);
        TEST_ASSERT_TRUE(column >= previous);
        TEST_ASSERT_TRUE(column - previous <= 1 || columns > 100);
        previous = column;
        // Symmetric about the middle of the sweep.
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, arcFraction(theta, sweep) + arcFraction(sweep - theta, sweep));
        TEST_ASSERT_INT_WITHIN(1, columns - 1, column + arcColumn(sweep - theta, sweep, columns));
      }
    }
  }
  TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.5f, arcFraction(35.0f, 70.0f));
  // Columns are wider in angle at the ends of the swing than in the middle:
  // a tenth of the picture takes more than a tenth of a 90 degree sweep.
  TEST_ASSERT_TRUE(arcFraction(9.0f, 90.0f) < 0.1f);
  // Sweeps beyond 90 degrees are treated as 90.
  TEST_ASSERT_EQUAL_INT(arcColumn(45.0f, 90.0f, 71), arcColumn(45.0f, 170.0f, 71));
  TEST_ASSERT_EQUAL_INT(0, arcColumn(10.0f, 70.0f, 0));
}

// --- Text and patterns -----------------------------------------------------

void test_text_strip_of_hi_matches_bitmap() {
  static const char *kExpected[kStripRows] = {
      "#...#..###.",
      "#...#...#..",
      "#...#...#..",
      "#####...#..",
      "#...#...#..",
      "#...#...#..",
      "#...#..###.",
  };
  Strip strip;
  TEST_ASSERT_EQUAL_UINT32(2, static_cast<uint32_t>(rasteriseText("HI", testGlyphs, kWhite, strip)));
  TEST_ASSERT_EQUAL_INT(11, strip.columns);
  for (int row = 0; row < kStripRows; ++row) {
    for (int column = 0; column < strip.columns; ++column) {
      const uint16_t expected = kExpected[row][column] == '#' ? kWhite : kBlack;
      TEST_ASSERT_EQUAL_HEX16(expected, strip.at(column, row));
    }
  }
  TEST_ASSERT_EQUAL_HEX16(kBlack, strip.at(11, 0));  // outside the strip
  TEST_ASSERT_EQUAL_HEX16(kBlack, strip.at(-1, 3));

  // Lower case and stray spaces paint the same picture.
  Strip lower;
  rasteriseText("  hi \n", testGlyphs, kWhite, lower);
  TEST_ASSERT_TRUE(stripsEqual(strip, lower));
}

void test_text_is_clamped_and_blank_text_is_refused() {
  Strip strip;
  const char *longText = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  TEST_ASSERT_EQUAL_UINT32(kMaxTextChars, static_cast<uint32_t>(rasteriseText(longText, testGlyphs, kWhite, strip)));
  TEST_ASSERT_EQUAL_INT(6 * kMaxTextChars - 1, strip.columns);
  TEST_ASSERT_TRUE(strip.columns <= kMaxStripColumns);

  char clean[kMaxTextChars + 1];
  TEST_ASSERT_EQUAL_UINT32(kMaxTextChars, static_cast<uint32_t>(normaliseText(longText, clean, sizeof(clean))));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVWX", clean);
  // A clamp that lands on a space does not leave it at the end.
  TEST_ASSERT_EQUAL_UINT32(23, static_cast<uint32_t>(normaliseText("it was the best of time and more", clean,
                                                                    sizeof(clean))));
  TEST_ASSERT_EQUAL_STRING("IT WAS THE BEST OF TIME", clean);

  TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(rasteriseText("   ", testGlyphs, kWhite, strip)));
  TEST_ASSERT_EQUAL_INT(0, strip.columns);
  TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(rasteriseText(nullptr, testGlyphs, kWhite, strip)));
  TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(rasteriseText("HI", nullptr, kWhite, strip)));
  TEST_ASSERT_EQUAL_INT(0, strip.columns);

  // Characters the font lacks are drawn as their substitute, not dropped.
  TEST_ASSERT_EQUAL_UINT32(3, static_cast<uint32_t>(rasteriseText("H@I", testGlyphs, kWhite, strip)));
  TEST_ASSERT_EQUAL_INT(17, strip.columns);
  TEST_ASSERT_EQUAL_HEX16(kWhite, strip.at(8, 3));

  TEST_ASSERT_EQUAL_INT(0, textColumns(0));
  TEST_ASSERT_EQUAL_INT(29, textColumns(5));
  TEST_ASSERT_EQUAL_INT(kTwelveCharColumns, textColumns(kMaxGyroChars));
}

void test_patterns() {
  Strip rainbow;
  makeRainbow(rainbow);
  TEST_ASSERT_EQUAL_INT(kPatternColumns, rainbow.columns);
  for (int column = 0; column < rainbow.columns; ++column) {
    for (int row = 0; row < kStripRows; ++row) {
      TEST_ASSERT_NOT_EQUAL(kBlack, rainbow.at(column, row));
      TEST_ASSERT_EQUAL_HEX16(rainbow.at(column, 0), rainbow.at(column, row));
    }
  }
  TEST_ASSERT_EQUAL_HEX16(rgb565(255, 0, 0), rainbow.at(0, 0));               // red
  TEST_ASSERT_EQUAL_HEX16(rgb565(0, 255, 0), rainbow.at(kPatternColumns / 3, 0));      // green
  TEST_ASSERT_EQUAL_HEX16(rgb565(0, 0, 255), rainbow.at(2 * kPatternColumns / 3, 0));  // blue
  TEST_ASSERT_EQUAL_HEX16(hueColor(0.0f), hueColor(360.0f));
  TEST_ASSERT_EQUAL_HEX16(hueColor(300.0f), hueColor(-60.0f));

  Strip comet;
  Strip same;
  Strip other;
  makeComet(comet, 1234);
  makeComet(same, 1234);
  makeComet(other, 99);
  TEST_ASSERT_EQUAL_INT(kPatternColumns, comet.columns);
  TEST_ASSERT_TRUE(stripsEqual(comet, same));
  TEST_ASSERT_FALSE(stripsEqual(comet, other));
  const auto brightness = [&comet](int from, int to) {
    unsigned total = 0;
    for (int column = from; column < to; ++column) {
      for (int row = 0; row < kStripRows; ++row) {
        total += luma(comet.at(column, row));
      }
    }
    return total / static_cast<unsigned>(to - from);
  };
  const unsigned head = brightness(kPatternColumns - kCometHeadColumns, kPatternColumns);
  const unsigned nearTail = brightness(kPatternColumns - 30, kPatternColumns - kCometHeadColumns);
  const unsigned farTail = brightness(0, 30);
  TEST_ASSERT_TRUE(head > nearTail);
  TEST_ASSERT_TRUE(nearTail > farTail);
  TEST_ASSERT_EQUAL_HEX16(kWhite, comet.at(kPatternColumns - 1, kStripRows / 2));

  Strip card;
  makeTestCard(card);
  TEST_ASSERT_EQUAL_INT(kTestCardColumns, card.columns);
  for (int column = 0; column < card.columns; ++column) {
    TEST_ASSERT_EQUAL_HEX16(kTestCardTop, card.at(column, 0));  // TOP marker on row 0
    const bool tick = column % kTestCardTickEvery == 0;
    for (int row = 1; row < kStripRows; ++row) {
      if (tick) {
        TEST_ASSERT_EQUAL_HEX16(kWhite, card.at(column, row));
      } else {
        TEST_ASSERT_NOT_EQUAL(kWhite, card.at(column, row));
      }
    }
  }
  TEST_ASSERT_EQUAL_HEX16(kTestCardStart, card.at(1, 2));              // start block
  TEST_ASSERT_EQUAL_HEX16(kBlack, card.at(card.columns - 2, 2));       // nothing like it at the far side
  TEST_ASSERT_EQUAL_HEX16(kTestCardMid, card.at(15, kStripRows / 2));
  TEST_ASSERT_EQUAL_HEX16(kTestCardBase, card.at(14, kStripRows - 1));
  TEST_ASSERT_EQUAL_HEX16(kBlack, card.at(15, kStripRows - 1));

  // Rainbow-by-column recolours lit cells only.
  Strip text;
  rasteriseText("HI", testGlyphs, kWhite, text);
  colourByColumn(text);
  TEST_ASSERT_EQUAL_HEX16(hueColor(0.0f), text.at(0, 0));
  TEST_ASSERT_EQUAL_HEX16(kBlack, text.at(1, 0));
  TEST_ASSERT_EQUAL_HEX16(hueColor(360.0f * 8.0f / 11.0f), text.at(8, 3));

  TEST_ASSERT_EQUAL_HEX16(kBlack, scaleColor(kWhite, 0.0f));
  TEST_ASSERT_EQUAL_HEX16(kWhite, scaleColor(kWhite, 2.0f));
  TEST_ASSERT_TRUE(luma(scaleColor(kWhite, 0.5f)) < luma(kWhite));
}

// --- Geometry and setup rules ----------------------------------------------

void test_slit_layout_puts_row_zero_at_the_top_end() {
  int top = 0;
  int bottom = 0;
  slitBand(kSlitThinPx, top, bottom);
  TEST_ASSERT_EQUAL_INT(78, top);
  TEST_ASSERT_EQUAL_INT(94, bottom);
  slitBand(kSlitMidPx, top, bottom);
  TEST_ASSERT_EQUAL_INT(62, top);
  TEST_ASSERT_EQUAL_INT(110, bottom);

  // Top at x = 0, grip inset on: 520 px of picture, the 120 px at the hand end black.
  SlitLayout layout = makeLayout(false, true);
  TEST_ASSERT_EQUAL_INT(0, rowForX(layout, 0));
  TEST_ASSERT_EQUAL_INT(kStripRows - 1, rowForX(layout, 519));
  TEST_ASSERT_EQUAL_INT(-1, rowForX(layout, 520));
  TEST_ASSERT_EQUAL_INT(-1, rowForX(layout, 639));
  TEST_ASSERT_EQUAL_INT(-1, rowForX(layout, -1));

  // Top at x = 639: mirrored, the inset moves to the x = 0 end.
  layout = makeLayout(true, true);
  TEST_ASSERT_EQUAL_INT(0, rowForX(layout, 639));
  TEST_ASSERT_EQUAL_INT(kStripRows - 1, rowForX(layout, 120));
  TEST_ASSERT_EQUAL_INT(-1, rowForX(layout, 119));
  TEST_ASSERT_EQUAL_INT(-1, rowForX(layout, 640));

  // No inset: the whole bar, seven bands of equal size, in order.
  layout = makeLayout(false, false);
  int counts[kStripRows] = {};
  int previous = 0;
  for (int x = 0; x < kWandLengthPx; ++x) {
    const int row = rowForX(layout, x);
    TEST_ASSERT_TRUE(row >= previous && row < kStripRows);
    previous = row;
    ++counts[row];
  }
  for (int row = 0; row < kStripRows; ++row) {
    TEST_ASSERT_INT_WITHIN(1, kWandLengthPx / kStripRows, counts[row]);
  }

  // Gravity toward +x means the x = 639 end is down, so the top is at x = 0.
  TEST_ASSERT_FALSE(senseTopAtHighX(0.9f, true));
  TEST_ASSERT_TRUE(senseTopAtHighX(-0.9f, false));
  // Not clearly upright: keep the last known end.
  TEST_ASSERT_TRUE(senseTopAtHighX(0.3f, true));
  TEST_ASSERT_FALSE(senseTopAtHighX(-0.49f, false));
}

void test_pace_rules() {
  PacePlan plan = planPace(Pace::Gyro, Source::Text, 5, true);
  TEST_ASSERT_EQUAL(Pace::Gyro, plan.pace);
  TEST_ASSERT_EQUAL(PaceReason::None, plan.reason);

  plan = planPace(Pace::Gyro, Source::Text, kMaxGyroChars, true);
  TEST_ASSERT_EQUAL(Pace::Gyro, plan.pace);

  plan = planPace(Pace::Gyro, Source::Text, kMaxGyroChars + 1, true);
  TEST_ASSERT_EQUAL(Pace::Timed6, plan.pace);
  TEST_ASSERT_EQUAL(PaceReason::LongText, plan.reason);

  plan = planPace(Pace::Timed3, Source::BookLine, 4, true);
  TEST_ASSERT_EQUAL(Pace::Timed6, plan.pace);
  TEST_ASSERT_EQUAL(PaceReason::BookLine, plan.reason);

  plan = planPace(Pace::Gyro, Source::Rainbow, 0, false);
  TEST_ASSERT_EQUAL(Pace::Timed3, plan.pace);
  TEST_ASSERT_EQUAL(PaceReason::NoGyro, plan.reason);

  plan = planPace(Pace::Timed6, Source::TestCard, 0, false);
  TEST_ASSERT_EQUAL(Pace::Timed6, plan.pace);
  TEST_ASSERT_EQUAL(PaceReason::None, plan.reason);

  // Long text matters for the text source only.
  plan = planPace(Pace::Gyro, Source::Comet, kMaxTextChars, true);
  TEST_ASSERT_EQUAL(Pace::Gyro, plan.pace);
  // A corrupt stored value falls back to the default.
  plan = planPace(static_cast<Pace>(9), Source::Text, 3, true);
  TEST_ASSERT_EQUAL(Pace::Gyro, plan.pace);

  TEST_ASSERT_EQUAL(Pace::Timed3, nextPace(Pace::Gyro, true));
  TEST_ASSERT_EQUAL(Pace::Timed6, nextPace(Pace::Timed3, true));
  TEST_ASSERT_EQUAL(Pace::Gyro, nextPace(Pace::Timed6, true));
  TEST_ASSERT_EQUAL(Pace::Timed3, nextPace(Pace::Timed6, false));  // never lands on Gyro
  TEST_ASSERT_EQUAL_UINT32(kTimedShortMs, timedDurationMs(Pace::Timed3));
  TEST_ASSERT_EQUAL_UINT32(kTimedLongMs, timedDurationMs(Pace::Timed6));
  TEST_ASSERT_TRUE(isTimed(Pace::Timed6));
  TEST_ASSERT_FALSE(isTimed(Pace::Gyro));
}

// --- Simulated exposure ----------------------------------------------------

void test_simulated_exposure_matches_the_source_strip() {
  Strip source;
  rasteriseText("HIHIH", testGlyphs, kWhite, source);
  colourByColumn(source);
  TEST_ASSERT_EQUAL_INT(kHelloColumns, source.columns);

  // The photo: every redraw of the uneven sweep leaves one column of light,
  // in the order the slit showed them.
  const SimResult result = simulate(unevenRate, paramsFor(source.columns));
  Strip exposure;
  for (int column : result.lit) {
    TEST_ASSERT_TRUE(exposure.columns < kMaxStripColumns);
    for (int row = 0; row < kStripRows; ++row) {
      exposure.cells[exposure.columns][row] = source.at(column, row);
    }
    ++exposure.columns;
  }
  writeArtifact("lightbrush_source.ppm", source);
  writeArtifact("lightbrush_exposure.ppm", exposure);
  TEST_ASSERT_TRUE_MESSAGE(stripsEqual(source, exposure), "the simulated photo differs from the source strip");

  // Mirrored and swept the other way, the photo is the strip reversed.
  SweepParams mirrored = paramsFor(source.columns);
  mirrored.mirror = true;
  const SimResult back = simulate([](float t) { return -unevenRate(t); }, mirrored);
  TEST_ASSERT_EQUAL_INT(source.columns, static_cast<int>(back.lit.size()));
  for (int i = 0; i < source.columns; ++i) {
    TEST_ASSERT_EQUAL_INT(source.columns - 1 - i, back.lit[static_cast<size_t>(i)]);
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_constant_sweep_shows_every_column_once_in_order);
  RUN_TEST(test_uneven_sweep_shows_every_column_once_in_order);
  RUN_TEST(test_wide_sweep_is_covered_too);
  RUN_TEST(test_other_direction_latches_and_starts_at_column_zero);
  RUN_TEST(test_pause_gates_to_black_and_return_swing_paints_nothing);
  RUN_TEST(test_hand_tremor_does_not_flicker_or_reorder);
  RUN_TEST(test_uneven_loop_timing_still_covers_every_column);
  RUN_TEST(test_too_fast_sweep_skips_columns_and_never_queues);
  RUN_TEST(test_lead_keeps_columns_where_the_light_lands);
  RUN_TEST(test_constant_bias_produces_no_column_advance_while_still);
  RUN_TEST(test_stillness_window_refuses_motion_and_holes);
  RUN_TEST(test_hand_held_tremor_still_yields_a_bias);
  RUN_TEST(test_mount_rotation_does_not_change_yaw);
  RUN_TEST(test_long_sample_gap_is_skipped_not_integrated);
  RUN_TEST(test_stall_ends_the_pass_and_reports_coverage);
  RUN_TEST(test_hint_tells_a_short_sweep_from_a_fast_one);
  RUN_TEST(test_no_sweep_times_out);
  RUN_TEST(test_twitch_is_a_false_start_not_a_pass);
  RUN_TEST(test_false_starts_do_not_extend_the_arm_timeout);
  RUN_TEST(test_repeat_take_ignores_the_return_swing);
  RUN_TEST(test_timed_pace_walks_the_columns);
  RUN_TEST(test_column_pacer_caps_rate_and_follows_flush_time);
  RUN_TEST(test_arc_map_is_monotonic_bounded_and_symmetric);
  RUN_TEST(test_text_strip_of_hi_matches_bitmap);
  RUN_TEST(test_text_is_clamped_and_blank_text_is_refused);
  RUN_TEST(test_patterns);
  RUN_TEST(test_slit_layout_puts_row_zero_at_the_top_end);
  RUN_TEST(test_pace_rules);
  RUN_TEST(test_simulated_exposure_matches_the_source_strip);
  return UNITY_END();
}
