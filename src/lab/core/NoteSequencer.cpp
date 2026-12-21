#include "lab/core/NoteSequencer.h"

#include <algorithm>
#include <cmath>

namespace lab::core {

namespace {

constexpr float kTwoPi = 6.2831853f;
constexpr uint32_t kRingMask = kNoteQueueSize - 1;
static_assert((kNoteQueueSize & kRingMask) == 0, "kNoteQueueSize must be a power of two");

}  // namespace

NoteSequencer::NoteSequencer(uint32_t sampleRateHz)
    : sampleRateHz_(sampleRateHz == 0 ? kNoteSampleRateHz : sampleRateHz) {}

bool NoteSequencer::push(const Note &note) {
  const uint32_t head = head_.load(std::memory_order_relaxed);
  const uint32_t next = (head + 1) & kRingMask;
  if (next == tail_.load(std::memory_order_acquire)) {
    return false;
  }
  ring_[head] = note;
  head_.store(next, std::memory_order_release);
  return true;
}

void NoteSequencer::clear() {
  // Record where the queue ends now; render() drops up to there only.
  clearHead_.store(head_.load(std::memory_order_relaxed), std::memory_order_release);
  clearRequests_.fetch_add(1, std::memory_order_release);
}

// Called from the producer thread while render() may be running on the audio
// task. The order of the loads matters: the ring is read BEFORE sounding_, and
// render() raises sounding_ BEFORE it pops. So if this sees the ring empty
// because a note was just popped, the load of sounding_ that follows is
// guaranteed to see that note as sounding (or already finished). Reading
// sounding_ first would leave a window, on the silent -> first note
// transition, in which a note that has not played yet looks idle.
bool NoteSequencer::idle() const {
  const bool queueEmpty =
      head_.load(std::memory_order_acquire) == tail_.load(std::memory_order_acquire);
  const bool clearsHandled = clearRequests_.load(std::memory_order_acquire) ==
                             clearHandled_.load(std::memory_order_acquire);
  return queueEmpty && clearsHandled && !sounding_.load(std::memory_order_acquire);
}

void NoteSequencer::reset() {
  head_.store(0, std::memory_order_relaxed);
  tail_.store(0, std::memory_order_relaxed);
  clearHandled_.store(clearRequests_.load(std::memory_order_relaxed), std::memory_order_relaxed);
  clearHead_.store(0, std::memory_order_relaxed);
  sounding_.store(false, std::memory_order_release);
  framesLeft_ = 0;
  framesTotal_ = 0;
}

bool NoteSequencer::pop(Note &note) {
  const uint32_t tail = tail_.load(std::memory_order_relaxed);
  if (tail == head_.load(std::memory_order_acquire)) {
    return false;
  }
  note = ring_[tail];
  tail_.store((tail + 1) & kRingMask, std::memory_order_release);
  return true;
}

void NoteSequencer::beginNote(const Note &note) {
  current_ = note;
  current_.amp = std::max(0.0f, std::min(1.0f, note.amp));
  framesTotal_ = static_cast<uint32_t>((static_cast<uint64_t>(note.durMs) * sampleRateHz_) / 1000u);
  framesLeft_ = framesTotal_;
  attackFrames_ = std::max<uint32_t>(1, static_cast<uint32_t>(kNoteAttackMs * sampleRateHz_ / 1000.0f));
  releaseFrames_ =
      std::max<uint32_t>(1, static_cast<uint32_t>(kNoteReleaseMs * sampleRateHz_ / 1000.0f));
  phase_ = 0.0f;
  phaseStep_ = kTwoPi * static_cast<float>(note.freqHz) / static_cast<float>(sampleRateHz_);
}

void NoteSequencer::render(int16_t *mono, size_t frames) {
  if (mono == nullptr) {
    return;
  }

  // A clear() empties the queue as of the clear() call (notes pushed after it
  // stay) and shortens the sounding note to its release tail, so the cut is
  // click-free. The tail only ever moves forward: if this task already popped
  // past the clear point, there is nothing left to drop.
  const uint32_t clearRequests = clearRequests_.load(std::memory_order_acquire);
  if (clearRequests != clearHandled_.load(std::memory_order_relaxed)) {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    const uint32_t head = head_.load(std::memory_order_acquire);
    const uint32_t clearHead = clearHead_.load(std::memory_order_acquire);
    // Otherwise the sounding note was pushed after the clear: leave it alone.
    if (((clearHead - tail) & kRingMask) <= ((head - tail) & kRingMask)) {
      tail_.store(clearHead, std::memory_order_release);
      if (framesLeft_ > releaseFrames_) {
        framesLeft_ = releaseFrames_;
      }
    }
    clearHandled_.store(clearRequests, std::memory_order_release);
  }

  for (size_t i = 0; i < frames; ++i) {
    if (framesLeft_ == 0) {
      // Raise sounding_ before the note leaves the ring (see idle()): between
      // the pop and the first rendered frame the note is in neither place.
      const bool queued =
          head_.load(std::memory_order_acquire) != tail_.load(std::memory_order_relaxed);
      if (queued) {
        sounding_.store(true, std::memory_order_release);
      }
      Note next;
      if (!queued || !pop(next)) {
        sounding_.store(false, std::memory_order_release);
        std::fill(mono + i, mono + frames, static_cast<int16_t>(0));
        return;
      }
      beginNote(next);
      if (framesLeft_ == 0) {
        mono[i] = 0;
        continue;
      }
    }

    float sample = 0.0f;
    if (current_.freqHz != 0 && current_.amp > 0.0f) {
      switch (current_.wave) {
        case Wave::Square:
          sample = (phase_ < 3.14159265f ? 1.0f : -1.0f) * kNoteSquareLevel;
          break;
        case Wave::Noise:
          noiseState_ ^= noiseState_ << 13;
          noiseState_ ^= noiseState_ >> 17;
          noiseState_ ^= noiseState_ << 5;
          sample = static_cast<float>(noiseState_ >> 8) * (2.0f / 16777216.0f) - 1.0f;
          break;
        case Wave::Sine:
        default:
          sample = std::sin(phase_);
          break;
      }
      phase_ += phaseStep_;
      if (phase_ >= kTwoPi) {
        phase_ -= kTwoPi;
      }
    }

    // Linear attack and release; short notes get a triangle.
    const uint32_t played = framesTotal_ - framesLeft_;
    float envelope = 1.0f;
    if (played < attackFrames_) {
      envelope = static_cast<float>(played) / static_cast<float>(attackFrames_);
    }
    if (framesLeft_ <= releaseFrames_) {
      envelope = std::min(envelope, static_cast<float>(framesLeft_ - 1) /
                                        static_cast<float>(releaseFrames_));
    }

    const float scaled = sample * envelope * current_.amp * static_cast<float>(kNotePeak);
    const int32_t value = static_cast<int32_t>(scaled);
    mono[i] = static_cast<int16_t>(std::max<int32_t>(-kNotePeak, std::min<int32_t>(kNotePeak, value)));
    --framesLeft_;
  }

  if (framesLeft_ == 0 && head_.load(std::memory_order_acquire) ==
                              tail_.load(std::memory_order_relaxed)) {
    sounding_.store(false, std::memory_order_release);
  }
}

void NoteSequencer::renderThunk(void *ctx, int16_t *mono, size_t frames) {
  if (ctx == nullptr) {
    if (mono != nullptr) {
      std::fill(mono, mono + frames, static_cast<int16_t>(0));
    }
    return;
  }
  static_cast<NoteSequencer *>(ctx)->render(mono, frames);
}

}  // namespace lab::core
