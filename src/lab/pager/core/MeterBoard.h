#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

enum class LaneState : uint8_t { Running, Waiting, Done, Failed };

const char *laneStateName(LaneState state);  // lower case, as the API takes it
// "running" / "waiting" / "done" / "failed" (any case).
bool parseLaneState(const char *text, LaneState &state);

// One /meter request, already parsed. Text fields may be nullptr ("not sent").
struct MeterUpdate {
  const char *id = nullptr;
  const char *label = nullptr;
  const char *note = nullptr;
  bool hasValue = false;
  float value = 0.0f;
  bool hasMax = false;
  float max = 0.0f;
  bool hasState = false;
  LaneState state = LaneState::Running;
  bool remove = false;  // v=-1
};

enum class MeterOutcome : uint8_t {
  Created,
  Updated,
  Removed,
  NotFound,  // remove of an id that has no lane
  Invalid,   // see MeterResult::reason
};

enum class MeterEvent : uint8_t { None, Done, Failed };

struct MeterResult {
  MeterOutcome outcome = MeterOutcome::Invalid;
  MeterEvent event = MeterEvent::None;  // set on the update that finishes a lane
  bool enteredWaiting = false;          // this update moved the lane into Waiting
  uint32_t ranMs = 0;                   // time in Running before this update
  int lane = -1;
  const char *reason = "";  // why it was Invalid, for the HTTP 400 body
};

struct EtaSample {
  uint32_t tMs = 0;
  float value = 0.0f;
};

struct Lane {
  bool used = false;
  bool determinate = false;  // has value / max; otherwise a state lane
  LaneState state = LaneState::Running;
  bool stallAlerted = false;
  float value = 0.0f;
  float max = 0.0f;
  uint32_t createdMs = 0;   // start of this run
  uint32_t stateSinceMs = 0;  // when the lane entered its current state
  uint32_t updatedMs = 0;
  uint32_t finishedMs = 0;  // valid when finished()
  uint32_t order = 0;       // creation order, for a stable screen layout
  char id[kMaxIdChars + 1] = {};
  char label[kMaxLabelChars + 1] = {};
  char note[kMaxNoteChars + 1] = {};
  EtaSample samples[kEtaSamples] = {};
  uint8_t sampleCount = 0;
  uint8_t sampleHead = 0;

  bool finished() const { return state == LaneState::Done || state == LaneState::Failed; }
};

struct MeterTick {
  int stalledLane = -1;  // a lane that just crossed kStallAlertMs (reported once)
  bool changed = false;  // a lane was removed (finished long ago, or abandoned)
};

// Up to kMaxMeters progress lanes, keyed by id. Running lanes go grey, report
// one stall and are dropped when they fall silent. Waiting lanes (a job, or a
// coding agent, that needs you) never go grey or stall and are dropped only
// after kWaitingAbandonMs. Done lanes linger kMeterFinishedLingerMs; Failed
// lanes stay until a tap clears them.
class MeterBoard {
 public:
  MeterResult update(const MeterUpdate &update, uint32_t nowMs);
  // Housekeeping; call every loop. At most one stall is reported per call.
  MeterTick tick(uint32_t nowMs);
  // Removes finished (Done and Failed) and stale lanes: a tap on the meter
  // screen. True when something was removed.
  bool clearInactive(uint32_t nowMs);
  void clear();

  size_t count() const;
  // Lane in slot `slot` (0 .. kMaxMeters - 1); check used.
  const Lane &lane(size_t slot) const { return lanes_[slot < kMaxMeters ? slot : 0]; }
  // The index-th lane on screen (creation order); nullptr past the end.
  const Lane *displayLane(size_t index) const;

  // No update for kMeterStaleMs while Running: drawn grey. Never Waiting.
  static bool isStale(const Lane &lane, uint32_t nowMs);
  // Seconds since the run began (frozen once finished).
  static uint32_t elapsedSeconds(const Lane &lane, uint32_t nowMs);
  // 0..100 for a determinate lane, -1 otherwise.
  static int percent(const Lane &lane);
  // Remaining seconds by a straight line through the update history, counted
  // down since the last update. False when it cannot be estimated (fewer than
  // two updates, no progress, finished, stale, or a state lane).
  static bool etaSeconds(const Lane &lane, uint32_t nowMs, uint32_t &seconds);
  // The text on the right of a lane: "28% - 41M LEFT", "RUNNING 12:05" (M:SS
  // under an hour, then "3H"), "DONE IN 1H 12M", "FAILED AFTER 3M",
  // "28% - NO UPDATE 14M".
  static void formatStatus(const Lane &lane, uint32_t nowMs, char *out, size_t cap);

 private:
  int findLane(const char *id) const;
  int freeOrEvictedSlot();

  Lane lanes_[kMaxMeters];
  uint32_t nextOrder_ = 1;
};

}  // namespace lab::pager
