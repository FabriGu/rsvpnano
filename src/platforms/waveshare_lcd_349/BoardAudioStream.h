#pragma once

#include <Arduino.h>

// Continuous PCM output on the bar board's ES8311 speaker path. Bar board only:
// it is not part of Board::Audio, so other boards need no stubs. Used by
// src/lab/hal/AudioEngine.
namespace Board::AudioStream {

// Prepares the stream on the main thread: checks the codec, enables the
// amplifier rail and writes the DAC volume register (0xBF = 0 dB). Returns
// false when there is no working codec; the caller then runs silent.
bool begin(uint8_t dacReg);

// Blocks until `frames` interleaved stereo frames are queued or the timeout
// passes. Safe from the audio task: I2S only, no I2C.
bool writeFrames(const int16_t *stereo, size_t frames, uint32_t timeoutMs);

// Silences whatever is still queued. Call on the main thread after the writer
// has stopped.
void end();

uint32_t sampleRateHz();

}  // namespace Board::AudioStream
