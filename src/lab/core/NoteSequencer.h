#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace lab::core {

enum class Wave : uint8_t {
  Sine = 0,
  Square,
  Noise,
};

// One queued cue. freqHz == 0 (or amp == 0) is a rest of durMs.
struct Note {
  uint16_t freqHz = 0;
  uint16_t durMs = 0;
  float amp = 0.0f;  // 0..1 of the sequencer's full scale
  Wave wave = Wave::Sine;
};

constexpr uint32_t kNoteSampleRateHz = 16000;
constexpr size_t kNoteQueueSize = 32;  // power of two; holds kNoteQueueSize - 1 notes
constexpr float kNoteAttackMs = 4.0f;
constexpr float kNoteReleaseMs = 4.0f;
// Output never exceeds this (0.45 of int16 full scale), matching the audio
// engine's limiter, so cues cannot clip the small speaker.
constexpr int16_t kNotePeak = 14745;
constexpr float kNoteSquareLevel = 0.6f;  // squares are louder than sines at equal peak

// Plays queued notes one after another: a monophonic cue player.
//
// Single producer, single consumer: push()/clear() from the main loop, render()
// from the audio task. The ring uses atomic indices, takes no locks and never
// allocates.
class NoteSequencer {
 public:
  explicit NoteSequencer(uint32_t sampleRateHz = kNoteSampleRateHz);

  // Producer side. push() returns false when the queue is full (note dropped).
  bool push(const Note &note);
  // Drops everything queued so far and cuts the sounding note (with a short
  // release). Notes pushed after clear() are kept, so clear() then push() is
  // the way to play fresh feedback over stale cues.
  void clear();
  // True when nothing is queued and nothing is sounding. Producer side: a note
  // pushed from this thread is never reported idle before it has played.
  bool idle() const;
  // Back to the freshly constructed state. Only while no render() can be
  // running (the audio task is stopped).
  void reset();

  // Consumer side: fills `frames` mono samples.
  void render(int16_t *mono, size_t frames);

  // Adapter for lab::audio::start(&NoteSequencer::renderThunk, &sequencer).
  static void renderThunk(void *ctx, int16_t *mono, size_t frames);

 private:
  bool pop(Note &note);
  void beginNote(const Note &note);

  uint32_t sampleRateHz_;
  Note ring_[kNoteQueueSize];
  std::atomic<uint32_t> head_{0};  // written by the producer
  std::atomic<uint32_t> tail_{0};  // written by the consumer
  std::atomic<uint32_t> clearRequests_{0};
  std::atomic<uint32_t> clearHead_{0};  // head_ at the latest clear()
  std::atomic<bool> sounding_{false};

  std::atomic<uint32_t> clearHandled_{0};

  // Consumer-only state.
  Note current_;
  uint32_t framesLeft_ = 0;
  uint32_t framesTotal_ = 0;
  uint32_t attackFrames_ = 1;
  uint32_t releaseFrames_ = 1;
  float phase_ = 0.0f;
  float phaseStep_ = 0.0f;
  uint32_t noiseState_ = 0x2545F491u;
};

}  // namespace lab::core
