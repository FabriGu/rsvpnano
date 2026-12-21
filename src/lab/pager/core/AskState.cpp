#include "lab/pager/core/AskState.h"

#include <cmath>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

const char *askStatusName(AskStatus status) {
  switch (status) {
    case AskStatus::Pending:
      return "pending";
    case AskStatus::Answered:
      return "answered";
    case AskStatus::Expired:
      return "expired";
    case AskStatus::None:
    default:
      return "none";
  }
}

uint16_t AskState::begin(const char *question, const char *optionA, const char *optionB,
                         uint32_t timeoutS, uint32_t nowMs, bool tiltAnswers) {
  if (pending()) {
    return 0;
  }
  if (timeoutS == 0) {
    timeoutS = kAskDefaultTimeoutS;
  }
  if (timeoutS < kAskMinTimeoutS) {
    timeoutS = kAskMinTimeoutS;
  } else if (timeoutS > kAskMaxTimeoutS) {
    timeoutS = kAskMaxTimeoutS;
  }

  id_ = nextId_;
  nextId_ = static_cast<uint16_t>(nextId_ + 1);
  if (nextId_ == 0) {
    nextId_ = 1;
  }
  status_ = AskStatus::Pending;
  chosen_ = -1;
  startMs_ = nowMs;
  timeoutMs_ = timeoutS * 1000u;
  tiltAnswers_ = tiltAnswers;
  disarmTilt();
  copyText(question_, sizeof(question_), question);
  copyText(optionA_, sizeof(optionA_), optionA);
  copyText(optionB_, sizeof(optionB_), optionB);
  return id_;
}

uint32_t AskState::remainingSeconds(uint32_t nowMs) const {
  if (!pending()) {
    return 0;
  }
  const uint32_t elapsed = elapsedMs(nowMs, startMs_);
  return elapsed >= timeoutMs_ ? 0 : (timeoutMs_ - elapsed + 999u) / 1000u;
}

bool AskState::answer(int side) {
  if (!pending() || (side != 0 && side != 1)) {
    return false;
  }
  chosen_ = side;
  status_ = AskStatus::Answered;
  return true;
}

float AskState::tiltProgress(uint32_t nowMs) const {
  if (!pending() || !tiltArmed_ || tiltSide_ < 0) {
    return 0.0f;
  }
  const uint32_t held = elapsedMs(nowMs, tiltSinceMs_);
  return held >= kTiltAnswerHoldMs ? 1.0f
                                   : static_cast<float>(held) / static_cast<float>(kTiltAnswerHoldMs);
}

void AskState::disarmTilt() {
  tiltArmed_ = false;
  tiltSide_ = -1;
  tiltSinceMs_ = 0;
}

bool AskState::feedTilt(float longAxisG, uint32_t nowMs) {
  if (!pending() || !tiltAnswers_ || !std::isfinite(longAxisG)) {
    return false;
  }
  const float magnitude = std::fabs(longAxisG);
  if (magnitude < kTiltLevelG) {
    tiltArmed_ = true;
    tiltSide_ = -1;
    return false;
  }
  if (!tiltArmed_) {
    return false;
  }
  if (magnitude < kTiltAnswerG) {
    tiltSide_ = -1;  // between level and tilted: the hold starts over
    return false;
  }
  const int side = longAxisG > 0.0f ? 1 : 0;  // the low end picks its own side
  if (side != tiltSide_) {
    tiltSide_ = side;
    tiltSinceMs_ = nowMs;
    return false;
  }
  if (elapsedMs(nowMs, tiltSinceMs_) < kTiltAnswerHoldMs) {
    return false;
  }
  return answer(side);
}

bool AskState::tick(uint32_t nowMs) {
  if (!pending() || elapsedMs(nowMs, startMs_) < timeoutMs_) {
    return false;
  }
  status_ = AskStatus::Expired;
  chosen_ = -1;
  return true;
}

void AskState::reset() {
  const uint16_t nextId = nextId_;
  *this = AskState{};
  nextId_ = nextId;  // ids keep counting so an old id never names a new question
}

}  // namespace lab::pager
