#include "RainstickTestSupport.h"

// Optional artifacts for an ear / eye check on the Mac: rainstick.wav and ten
// PPM frames, written only when LAB_ARTIFACT_DIR is set.

namespace rainstick_test {

namespace {

bool writeWav(const std::string &path, const std::vector<int16_t> &samples) {
  std::FILE *file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
  const uint32_t rate = kSynthSampleRateHz;
  uint8_t header[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
                        16,  0,   0,   0,   1, 0, 1, 0, 0,   0,   0,   0,   0,   0,   0,   0,
                        2,   0,   16,  0,   'd', 'a', 't', 'a', 0, 0, 0, 0};
  const auto put32 = [&header](size_t at, uint32_t value) {
    for (size_t i = 0; i < 4; ++i) {
      header[at + i] = static_cast<uint8_t>(value >> (8 * i));
    }
  };
  put32(4, 36 + dataBytes);
  put32(24, rate);
  put32(28, rate * 2);
  put32(40, dataBytes);
  bool ok = std::fwrite(header, 1, sizeof(header), file) == sizeof(header);
  for (int16_t sample : samples) {  // little-endian regardless of the host
    const uint8_t bytes[2] = {static_cast<uint8_t>(sample & 0xFF), static_cast<uint8_t>((sample >> 8) & 0xFF)};
    ok = ok && std::fwrite(bytes, 1, 2, file) == 2;
  }
  return std::fclose(file) == 0 && ok;
}

bool writePpm(const std::string &path, const SandSim &sim, const SandPalette &palette) {
  std::vector<uint8_t> rgb(static_cast<size_t>(kScreenWidthPx) * kScreenHeightPx * 3);
  uint16_t column[kScreenHeightPx];
  for (int x = 0; x < kScreenWidthPx; ++x) {
    rasterColumn(sim, palette, x, 0, kScreenHeightPx, column);
    for (int y = 0; y < kScreenHeightPx; ++y) {
      const uint16_t c = column[y];
      uint8_t *pixel = &rgb[(static_cast<size_t>(y) * kScreenWidthPx + x) * 3];
      pixel[0] = static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31);
      pixel[1] = static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63);
      pixel[2] = static_cast<uint8_t>((c & 0x1F) * 255 / 31);
    }
  }
  std::FILE *file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  std::fprintf(file, "P6\n%d %d\n255\n", kScreenWidthPx, kScreenHeightPx);
  const bool ok = std::fwrite(rgb.data(), 1, rgb.size(), file) == rgb.size();
  return std::fclose(file) == 0 && ok;
}

// One material's 14 s: level, slight tilt, steep pour (with a finger dam for a
// while), level, a shake, pour back. Driven the way the firmware drives it:
// a 33 ms frame runs the owed sim steps in a burst, audio is pulled in 15 ms
// blocks in between.
void test_artifacts() {
  const char *dir = std::getenv("LAB_ARTIFACT_DIR");
  if (dir == nullptr || dir[0] == '\0') {
    TEST_IGNORE_MESSAGE("LAB_ARTIFACT_DIR not set: no rainstick.wav / PPM frames written");
  }
  const std::string base(dir);
  const SandPalette palette = testPalette();
  const uint32_t frameTimesMs[10] = {500, 2000, 3500, 4400, 5000, 5600, 6600, 9100, 10800, 12500};

  std::vector<int16_t> wav;
  Level level;
  int framesWritten = 0;
  uint32_t dropped = 0;
  for (uint8_t material = 0; material < kMaterialCount; ++material) {
    Bench bench(kSeed + material);
    RainSynth synth;
    synth.reset(kSeed);
    synth.setMaterial(material);
    StepClock clock;
    uint32_t nextFrameMs = 0;
    bool shaken = false;
    for (uint32_t blockMs = 0; blockMs < 14000; blockMs += 15) {
      while (nextFrameMs <= blockMs) {
        const uint32_t t = nextFrameMs;
        float g = 0.0f;
        if (t >= 1000 && t < 4000) {
          g = 0.18f;
        } else if (t >= 4000 && t < 8000) {
          g = 0.55f;
        } else if (t >= 10000) {
          g = -0.5f;
        }
        if (t >= 4300 && t < 6000) {
          bench.sim.setDam(150, 43);
        } else {
          bench.sim.clearDam();
        }
        if (t >= 9000 && !shaken) {
          shaken = true;
          bench.sim.scatter();
          synth.thunder();
        }
        const int steps = clock.advance(33);
        for (int step = 0; step < steps; ++step) {
          bench.sim.step(g);
          uint32_t overflow = bench.sim.impactOverflow();
          for (int i = 0; i < bench.sim.impactCount(); ++i) {
            if (!synth.push(bench.sim.impacts()[i])) {
              ++overflow;
              ++dropped;
            }
          }
          synth.addOverflow(overflow);
        }
        if (material == 0 && framesWritten < 10 && t >= frameTimesMs[framesWritten]) {
          char name[32];
          std::snprintf(name, sizeof(name), "/rainstick_%02d.ppm", framesWritten);
          TEST_ASSERT_TRUE_MESSAGE(writePpm(base + name, bench.sim, palette), "could not write a PPM frame");
          ++framesWritten;
        }
        bench.sim.decayGlow(kMaterials[material].glowDecayPerFrame);  // as the firmware does after a frame
        nextFrameMs += 33;
      }
      renderInto(synth, kBlock, level, &wav);
    }
  }
  TEST_ASSERT_EQUAL_INT(10, framesWritten);
  TEST_ASSERT_TRUE_MESSAGE(writeWav(base + "/rainstick.wav", wav), "could not write rainstick.wav");
  TEST_ASSERT_LESS_OR_EQUAL_INT(kOutputPeakCounts, level.peak);
  char message[160];
  std::snprintf(message, sizeof(message), "wrote %s/rainstick.wav (%.0f s, peak %d, RMS %.0f, %u ring drops) and 10 PPM frames",
                dir, static_cast<double>(wav.size()) / kSynthSampleRateHz, level.peak, level.rms(),
                static_cast<unsigned>(dropped));
  TEST_MESSAGE(message);
}

}  // namespace

void runArtifactTests() {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_artifacts);
}

}  // namespace rainstick_test
