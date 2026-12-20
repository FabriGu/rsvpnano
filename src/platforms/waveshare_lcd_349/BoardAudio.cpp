#include "platforms/common/Es8311BoardAudio.h"

#include <Wire.h>

#include "board/BoardAudio.h"
#include "drivers/audio/es8311/Es8311.h"
#include "platforms/waveshare_lcd_349/BoardAudioStream.h"
#include "platforms/waveshare_lcd_349/WaveshareLcd349.h"

namespace {

BoardDrivers::Es8311::Context gAudioContext = {
    &Wire1,
    WaveshareLcd349::AudioWiring::kEs8311Address,
    I2S_NUM_0,
    WaveshareLcd349::AudioWiring::kMclkPin,
    WaveshareLcd349::AudioWiring::kBclkPin,
    WaveshareLcd349::AudioWiring::kWsPin,
    WaveshareLcd349::AudioWiring::kDoutPin,
};

}  // namespace

namespace Board::Audio {

bool begin() { return BoardPlatform::Es8311BoardAudio::begin(gAudioContext); }

bool beep() { return BoardPlatform::Es8311BoardAudio::beep(gAudioContext); }

bool available() { return BoardPlatform::Es8311BoardAudio::available(gAudioContext); }

}  // namespace Board::Audio

// Bar-board-only PCM stream for the Lab. It reuses the codec context and the
// I2S driver exactly as Board::Audio::begin() installed them (TX only, 16 kHz,
// 4 x 240 frames); nothing here reconfigures I2S.
namespace Board::AudioStream {

bool begin(uint8_t dacReg) {
  if (!BoardDrivers::Es8311::available(gAudioContext)) {
    ESP_LOGW(kAudioTag, "Audio stream unavailable: codec not initialised");
    return false;
  }
  if (!enableAudioRail()) {
    ESP_LOGW(kAudioTag, "Audio stream unavailable: amplifier rail");
    return false;
  }
  if (!BoardDrivers::Es8311::setDacVolume(gAudioContext, dacReg)) {
    ESP_LOGW(kAudioTag, "Audio stream unavailable: DAC volume write failed");
    return false;
  }
  i2s_zero_dma_buffer(gAudioContext.i2sPort);
  return true;
}

bool writeFrames(const int16_t *stereo, size_t frames, uint32_t timeoutMs) {
  return BoardDrivers::Es8311::writeSamples(gAudioContext, stereo, frames * 2U, timeoutMs);
}

void end() {
  if (gAudioContext.i2sInitialized) {
    i2s_zero_dma_buffer(gAudioContext.i2sPort);
  }
}

uint32_t sampleRateHz() { return gAudioContext.sampleRateHz; }

}  // namespace Board::AudioStream
