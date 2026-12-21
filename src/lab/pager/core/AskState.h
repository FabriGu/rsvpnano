#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

enum class AskStatus : uint8_t { None, Pending, Answered, Expired };

const char *askStatusName(AskStatus status);  // "none" / "pending" / "answered" / "expired"

// One yes/no question from a script, answered by a tap on the left or right
// half or by tilting the bar toward one end. Only one question is live at a
// time; the last result stays readable until the next question replaces it.
class AskState {
 public:
  // Starts a question. Returns its id, or 0 when one is still pending.
  // timeoutS is clamped to [kAskMinTimeoutS, kAskMaxTimeoutS]; 0 means the default.
  // tiltAnswers false: only a tap answers (/ask tilt=0, used for permission
  // questions, where a bump must never pick an option).
  uint16_t begin(const char *question, const char *optionA, const char *optionB, uint32_t timeoutS,
                 uint32_t nowMs, bool tiltAnswers = true);

  bool pending() const { return status_ == AskStatus::Pending; }
  AskStatus status() const { return status_; }
  // Status of a given id; None when that id is not the current question.
  AskStatus statusFor(uint16_t id) const { return (id != 0 && id == id_) ? status_ : AskStatus::None; }
  uint16_t id() const { return id_; }
  const char *question() const { return question_; }
  const char *option(int side) const { return side == 0 ? optionA_ : optionB_; }
  // 0 = option A (left), 1 = option B (right), -1 = not answered.
  int chosen() const { return chosen_; }
  // The chosen option's text; "" until answered.
  const char *answer() const { return chosen_ < 0 ? "" : option(chosen_); }
  uint32_t remainingSeconds(uint32_t nowMs) const;

  // A tap on one half. False when nothing is pending or side is not 0 or 1.
  bool answer(int side);
  // Feed the gravity component along the bar (positive = the right-hand end is
  // low). Answers with the low side once the tilt has been held beyond
  // kTiltAnswerG for kTiltAnswerHoldMs, but only after the bar has been level
  // since the question appeared, so a question that arrives while the bar is
  // already leaning answers nothing. Returns true on the sample that answers.
  // Always false for a question begun with tiltAnswers false.
  bool feedTilt(float longAxisG, uint32_t nowMs);
  // This question can be answered by tilt.
  bool tiltAnswers() const { return tiltAnswers_; }
  // The bar has been level since the question appeared, so a tilt counts.
  bool tiltArmed() const { return tiltArmed_; }
  // The side a tilt hold is building toward: 0 (A, left end low), 1 (B, right
  // end low) or -1 (no hold).
  int tiltSide() const { return tiltSide_; }
  // How far the current tilt hold is toward answering: 0..1 of
  // kTiltAnswerHoldMs (0 with no hold).
  float tiltProgress(uint32_t nowMs) const;
  // Forgets "has been level": the bar must be level again before a tilt counts.
  void disarmTilt();
  // Returns true on the call that expires the question.
  bool tick(uint32_t nowMs);
  void reset();

 private:
  AskStatus status_ = AskStatus::None;
  uint16_t id_ = 0;
  uint16_t nextId_ = 1;
  int chosen_ = -1;
  uint32_t startMs_ = 0;
  uint32_t timeoutMs_ = 0;
  bool tiltAnswers_ = true;
  bool tiltArmed_ = false;
  int tiltSide_ = -1;
  uint32_t tiltSinceMs_ = 0;
  char question_[kMaxQuestionChars + 1] = {};
  char optionA_[kMaxOptionChars + 1] = {};
  char optionB_[kMaxOptionChars + 1] = {};
};

}  // namespace lab::pager
