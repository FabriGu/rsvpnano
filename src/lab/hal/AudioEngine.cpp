#include "lab/hal/AudioEngine.h"

#include <algorithm>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "platforms/waveshare_lcd_349/BoardAudioStream.h"

namespace lab::audio {

namespace {

constexpr float kFadeStepPerBlock = 0.2f;  // 5 blocks = 75 ms to fade out or in
constexpr int kDmaBlocks = 4;  // I2S DMA buffers of kBlockFrames (Es8311 driver)

RenderFn gRender = nullptr;
void *gRenderCtx = nullptr;
std::atomic<bool> gStopRequested{false};
std::atomic<bool> gTaskAlive{false};
std::atomic<uint32_t> gHeartbeatMs{0};
SemaphoreHandle_t gDone = nullptr;
bool gRunning = false;  // main-loop view
uint8_t gVolumeLevel = kDefaultVolumeLevel;

int16_t gMono[kBlockFrames];
int16_t gStereo[kBlockFrames * 2];

int16_t limit(int32_t sample) {
  if (sample > kLimitPeak) {
    return kLimitPeak;
  }
  if (sample < -kLimitPeak) {
    return -kLimitPeak;
  }
  return static_cast<int16_t>(sample);
}

void audioTask(void *) {
  float gain = 0.0f;
  while (!gStopRequested.load(std::memory_order_acquire)) {
    gRender(gRenderCtx, gMono, kBlockFrames);

    const uint32_t sinceHeartbeat = millis() - gHeartbeatMs.load(std::memory_order_acquire);
    const float target = sinceHeartbeat > kHeartbeatTimeoutMs ? 0.0f : 1.0f;
    const float blockStartGain = gain;
    if (gain < target) {
      gain = min(target, gain + kFadeStepPerBlock);
    } else if (gain > target) {
      gain = max(target, gain - kFadeStepPerBlock);
    }
    const float gainStep = (gain - blockStartGain) / static_cast<float>(kBlockFrames);

    float frameGain = blockStartGain;
    for (size_t i = 0; i < kBlockFrames; ++i) {
      frameGain += gainStep;
      const int16_t sample = limit(static_cast<int32_t>(static_cast<float>(gMono[i]) * frameGain));
      gStereo[i * 2] = sample;
      gStereo[i * 2 + 1] = sample;
    }

    // Blocks until the DMA queue has room: this is what paces the task.
    if (!Board::AudioStream::writeFrames(gStereo, kBlockFrames, kWriteTimeoutMs)) {
      vTaskDelay(pdMS_TO_TICKS(20));  // I2S refused: do not spin
    }
  }

  gTaskAlive.store(false, std::memory_order_release);
  xSemaphoreGive(gDone);
  vTaskDelete(nullptr);
}

}  // namespace

bool start(RenderFn fn, void *ctx) {
  if (fn == nullptr) {
    return false;
  }
  if (gRunning) {
    Serial.println("[lab-audio] start ignored: already running");
    return false;
  }
  if (gTaskAlive.load(std::memory_order_acquire)) {
    // A previous stop() timed out and that task is still inside an I2S write.
    Serial.println("[lab-audio] start refused: previous audio task still finishing");
    return false;
  }
  if (gDone == nullptr) {
    gDone = xSemaphoreCreateBinary();
    if (gDone == nullptr) {
      Serial.println("[lab-audio] start failed: no memory for semaphore");
      return false;
    }
  }
  if (!Board::AudioStream::begin(kDacLevels[gVolumeLevel])) {
    Serial.println("[lab-audio] start failed: speaker unavailable (running silent)");
    return false;
  }

  xSemaphoreTake(gDone, 0);  // drop a stale give
  gRender = fn;
  gRenderCtx = ctx;
  gStopRequested.store(false, std::memory_order_release);
  gHeartbeatMs.store(millis(), std::memory_order_release);
  gTaskAlive.store(true, std::memory_order_release);
  if (xTaskCreatePinnedToCore(audioTask, "lab-audio", kTaskStackBytes, nullptr, kTaskPriority,
                              nullptr, kTaskCore) != pdPASS) {
    gTaskAlive.store(false, std::memory_order_release);
    Board::AudioStream::end();
    Serial.println("[lab-audio] start failed: could not create task");
    return false;
  }
  gRunning = true;
  return true;
}

void stop() {
  if (!gRunning) {
    return;
  }
  gRunning = false;
  gStopRequested.store(true, std::memory_order_release);
  if (xSemaphoreTake(gDone, pdMS_TO_TICKS(kStopTimeoutMs)) != pdTRUE) {
    // Never delete the task from outside: it may hold the I2S driver's lock.
    Serial.println("[lab-audio] stop timed out; task will exit on its own");
  }
  Board::AudioStream::end();
}

bool playBlocking(RenderFn fn, void *ctx, uint32_t durationMs) {
  if (fn == nullptr) {
    return false;
  }
  // The task shares gMono/gStereo, so it must be gone, not just stopping.
  if (gRunning || gTaskAlive.load(std::memory_order_acquire)) {
    Serial.println("[lab-audio] blocking cue refused: engine running");
    return false;
  }
  if (!Board::AudioStream::begin(kDacLevels[gVolumeLevel])) {
    Serial.println("[lab-audio] blocking cue failed: speaker unavailable");
    return false;
  }

  const uint32_t ms = durationMs < kBlockingMaxMs ? durationMs : kBlockingMaxMs;
  const size_t frames = static_cast<size_t>((static_cast<uint64_t>(ms) * kSampleRateHz) / 1000u);
  const size_t blocks = (frames + kBlockFrames - 1) / kBlockFrames;
  bool ok = true;
  for (size_t block = 0; block < blocks && ok; ++block) {
    fn(ctx, gMono, kBlockFrames);
    for (size_t i = 0; i < kBlockFrames; ++i) {
      gStereo[i * 2] = gStereo[i * 2 + 1] = limit(gMono[i]);
    }
    ok = Board::AudioStream::writeFrames(gStereo, kBlockFrames, kBlockingWriteTimeoutMs);
  }
  // end() zeroes what is still queued, so push silence until the last real
  // block has left the DMA ring (4 x 240 frames, as Board::Audio installs it).
  std::fill(gStereo, gStereo + kBlockFrames * 2, static_cast<int16_t>(0));
  for (int i = 0; i < kDmaBlocks && ok; ++i) {
    ok = Board::AudioStream::writeFrames(gStereo, kBlockFrames, kBlockingWriteTimeoutMs);
  }
  Board::AudioStream::end();
  if (!ok) {
    Serial.println("[lab-audio] blocking cue: I2S write timed out");
  }
  return ok;
}

bool running() { return gRunning; }

void heartbeat(uint32_t nowMs) { gHeartbeatMs.store(nowMs, std::memory_order_release); }

void setVolumeLevel(uint8_t level) {
  gVolumeLevel = level < kVolumeLevelCount ? level : kDefaultVolumeLevel;
  if (gRunning && !Board::AudioStream::begin(kDacLevels[gVolumeLevel])) {
    Serial.println("[lab-audio] volume write failed");
  }
}

uint8_t volumeLevel() { return gVolumeLevel; }

}  // namespace lab::audio
