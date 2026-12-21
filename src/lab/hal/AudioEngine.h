#pragma once

#include <Arduino.h>

#include "lab/core/Cues.h"

// Continuous audio for Lab modes: one render callback, pulled in 240-frame
// blocks (15 ms at 16 kHz) by a task on core 0.
namespace lab::audio {

// Fills `frames` mono samples. Runs on the audio task: no I2C, no Serial, no
// heap, no display; share state with the main loop only through atomics or a
// lock-free ring.
using RenderFn = void (*)(void *ctx, int16_t *mono, size_t frames);

constexpr size_t kBlockFrames = 240;
constexpr uint32_t kSampleRateHz = 16000;
// The speaker rattles above this; the task hard-limits every block to it.
constexpr int16_t kLimitPeak = 14745;  // 0.45 of full scale
// ES8311 DAC volume register per level: -12, -6, 0, +6 dB (0.5 dB per step).
constexpr uint8_t kDacLevels[] = {0xA7, 0xB3, 0xBF, 0xCB};
constexpr uint8_t kVolumeLevelCount = sizeof(kDacLevels) / sizeof(kDacLevels[0]);
constexpr uint8_t kDefaultVolumeLevel = 2;  // 0 dB; the beep path uses +32 dB
constexpr uint32_t kHeartbeatTimeoutMs = 250;
constexpr uint32_t kStopTimeoutMs = 300;
constexpr uint32_t kWriteTimeoutMs = 100;
constexpr uint32_t kTaskStackBytes = 4096;
constexpr UBaseType_t kTaskPriority = 5;
constexpr BaseType_t kTaskCore = 0;

// Main loop only. start() returns false, with a Serial message, when the codec
// is missing or the task cannot be created; the mode then runs silent.
// Starting while running swaps nothing: stop() first.
bool start(RenderFn fn, void *ctx);
// Idempotent. Waits up to kStopTimeoutMs for the task to finish its block.
void stop();
bool running();
// Call every loop while audio should play. If the main loop stalls for longer
// than kHeartbeatTimeoutMs the task fades to silence instead of droning.
void heartbeat(uint32_t nowMs);

// Plays durationMs (capped at kBlockingMaxMs) of fn synchronously on the main
// thread, at Lab Volume, with the same limiter as the task, then silences the
// output. For short cues where no task is running (the reader's Keepsake
// confirm). False, with a Serial message, while the engine runs or when the
// speaker is unavailable. Blocks for about durationMs. The cap covers every
// cue the reader plays (core::kBlockingCueMaxMs), so none is cut mid-note.
constexpr uint32_t kBlockingMaxMs = core::kBlockingCueMaxMs;
constexpr uint32_t kBlockingWriteTimeoutMs = 50;
bool playBlocking(RenderFn fn, void *ctx, uint32_t durationMs);

// Lab-wide volume (pref lab_vol), applied at the next start() and, when
// running, immediately.
void setVolumeLevel(uint8_t level);
uint8_t volumeLevel();

}  // namespace lab::audio
