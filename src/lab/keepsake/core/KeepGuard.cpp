#include "lab/keepsake/core/KeepGuard.h"

namespace lab::keepsake {

uint32_t bookIdFor(const char *path) {
  uint32_t hash = 2166136261u;  // FNV-1a
  if (path != nullptr) {
    for (const char *c = path; *c != '\0'; ++c) {
      hash ^= static_cast<uint8_t>(*c);
      hash *= 16777619u;
    }
  }
  return hash;
}

bool KeepGuard::armed(bool enabled, bool playing, uint32_t msSinceLastInput) {
  return enabled && (playing || msSinceLastInput < kPausedArmMs);
}

void KeepGuard::reset() {
  recentHead_ = 0;
  recentCount_ = 0;
  timeHead_ = 0;
  timeCount_ = 0;
  lockout_ = false;
}

const KeepGuard::Kept &KeepGuard::recent(size_t age) const {
  return recent_[(recentHead_ + kDuplicateMemory - 1 - age) % kDuplicateMemory];
}

bool KeepGuard::lockedOut(uint32_t nowMs) const {
  return lockout_ && nowMs - lockoutStartMs_ < kBurstLockoutMs;
}

KeepVerdict KeepGuard::check(uint32_t bookId, uint32_t sentenceStart, uint32_t nowMs) {
  if (lockedOut(nowMs)) {
    return KeepVerdict::Burst;
  }
  lockout_ = false;

  for (size_t age = 0; age < recentCount_; ++age) {
    const Kept &kept = recent(age);
    if (kept.bookId == bookId && kept.sentenceStart == sentenceStart) {
      return KeepVerdict::Duplicate;
    }
  }

  size_t inWindow = 0;
  for (size_t age = 0; age < timeCount_; ++age) {
    const uint32_t keptMs = times_[(timeHead_ + kBurstMaxKeeps - 1 - age) % kBurstMaxKeeps];
    if (nowMs - keptMs < kBurstWindowMs) {
      ++inWindow;
    }
  }
  if (inWindow >= kBurstMaxKeeps) {
    lockout_ = true;
    lockoutStartMs_ = nowMs;
    return KeepVerdict::Burst;
  }
  return KeepVerdict::Accept;
}

void KeepGuard::record(uint32_t bookId, uint32_t sentenceStart, uint32_t nowMs) {
  recent_[recentHead_].bookId = bookId;
  recent_[recentHead_].sentenceStart = sentenceStart;
  recentHead_ = (recentHead_ + 1) % kDuplicateMemory;
  if (recentCount_ < kDuplicateMemory) {
    ++recentCount_;
  }

  times_[timeHead_] = nowMs;
  timeHead_ = (timeHead_ + 1) % kBurstMaxKeeps;
  if (timeCount_ < kBurstMaxKeeps) {
    ++timeCount_;
  }
}

void KeepGuard::replaceLast(uint32_t bookId, uint32_t sentenceStart) {
  if (recentCount_ == 0) {
    return;
  }
  Kept &newest = recent_[(recentHead_ + kDuplicateMemory - 1) % kDuplicateMemory];
  newest.bookId = bookId;
  newest.sentenceStart = sentenceStart;
}

void KeepGuard::forgetLast() {
  if (recentCount_ > 0) {
    recentHead_ = (recentHead_ + kDuplicateMemory - 1) % kDuplicateMemory;
    --recentCount_;
  }
  if (timeCount_ > 0) {
    timeHead_ = (timeHead_ + kBurstMaxKeeps - 1) % kBurstMaxKeeps;
    --timeCount_;
  }
}

bool KeepGuard::matchesEarlier(uint32_t bookId, uint32_t sentenceStart) const {
  for (size_t age = 1; age < recentCount_; ++age) {
    const Kept &kept = recent(age);
    if (kept.bookId == bookId && kept.sentenceStart == sentenceStart) {
      return true;
    }
  }
  return false;
}

}  // namespace lab::keepsake
