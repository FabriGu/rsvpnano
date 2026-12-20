#include "lab/pager/core/MeterBoard.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerText.h"

namespace lab::pager {

namespace {

char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool equalsIgnoreCase(const char *a, const char *b) {
  for (; *a != '\0' && *b != '\0'; ++a, ++b) {
    if (lowerAscii(*a) != lowerAscii(*b)) {
      return false;
    }
  }
  return *a == '\0' && *b == '\0';
}

MeterResult invalid(const char *reason) {
  MeterResult result;
  result.outcome = MeterOutcome::Invalid;
  result.reason = reason;
  return result;
}

void pushSample(Lane &lane, uint32_t nowMs, float value) {
  lane.samples[lane.sampleHead] = EtaSample{nowMs, value};
  lane.sampleHead = static_cast<uint8_t>((lane.sampleHead + 1) % kEtaSamples);
  if (lane.sampleCount < kEtaSamples) {
    ++lane.sampleCount;
  }
}

const EtaSample &oldestSample(const Lane &lane) {
  return lane.samples[(lane.sampleHead + kEtaSamples - lane.sampleCount) % kEtaSamples];
}

const EtaSample &newestSample(const Lane &lane) {
  return lane.samples[(lane.sampleHead + kEtaSamples - 1) % kEtaSamples];
}

}  // namespace

const char *laneStateName(LaneState state) {
  switch (state) {
    case LaneState::Waiting:
      return "waiting";
    case LaneState::Done:
      return "done";
    case LaneState::Failed:
      return "failed";
    case LaneState::Running:
    default:
      return "running";
  }
}

bool parseLaneState(const char *text, LaneState &state) {
  if (text == nullptr) {
    return false;
  }
  const LaneState all[] = {LaneState::Running, LaneState::Waiting, LaneState::Done, LaneState::Failed};
  for (LaneState candidate : all) {
    if (equalsIgnoreCase(text, laneStateName(candidate))) {
      state = candidate;
      return true;
    }
  }
  return false;
}

int MeterBoard::findLane(const char *id) const {
  for (size_t i = 0; i < kMaxMeters; ++i) {
    if (lanes_[i].used && std::strcmp(lanes_[i].id, id) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// A free slot, else the least recently updated finished lane, else the least
// recently updated lane of any kind (a new job is worth more than an old one).
int MeterBoard::freeOrEvictedSlot() {
  int finishedVictim = -1;
  int anyVictim = -1;
  for (size_t i = 0; i < kMaxMeters; ++i) {
    const Lane &lane = lanes_[i];
    if (!lane.used) {
      return static_cast<int>(i);
    }
    // Wrap-safe "older than": compare ages via signed difference.
    if (anyVictim < 0 || static_cast<int32_t>(lane.updatedMs - lanes_[anyVictim].updatedMs) < 0) {
      anyVictim = static_cast<int>(i);
    }
    if (lane.finished() &&
        (finishedVictim < 0 ||
         static_cast<int32_t>(lane.updatedMs - lanes_[finishedVictim].updatedMs) < 0)) {
      finishedVictim = static_cast<int>(i);
    }
  }
  return finishedVictim >= 0 ? finishedVictim : anyVictim;
}

MeterResult MeterBoard::update(const MeterUpdate &update, uint32_t nowMs) {
  if (update.id == nullptr || update.id[0] == '\0') {
    return invalid("id is required");
  }
  if (std::strlen(update.id) > kMaxIdChars) {
    return invalid("id is too long");
  }

  int slot = findLane(update.id);
  if (update.remove) {
    MeterResult result;
    result.reason = "";
    if (slot < 0) {
      result.outcome = MeterOutcome::NotFound;
      return result;
    }
    lanes_[slot] = Lane{};
    result.outcome = MeterOutcome::Removed;
    result.lane = slot;
    return result;
  }

  if (!update.hasValue && !update.hasState) {
    return invalid("send v and max, or state=running|waiting|done|failed");
  }
  if (update.hasValue && !std::isfinite(update.value)) {
    return invalid("v is not a number");
  }
  if (update.hasValue && update.value < 0.0f) {
    return invalid("v must be 0 or more (v=-1 removes the lane)");
  }
  if (update.hasMax && (!std::isfinite(update.max) || update.max <= 0.0f)) {
    return invalid("max must be greater than 0");
  }
  const bool knownMax = update.hasMax || (slot >= 0 && lanes_[slot].determinate);
  if (update.hasValue && !knownMax) {
    return invalid("max is required with v");
  }

  MeterResult result;
  result.reason = "";
  const bool created = slot < 0;
  if (created) {
    slot = freeOrEvictedSlot();
    lanes_[slot] = Lane{};
    Lane &fresh = lanes_[slot];
    fresh.used = true;
    fresh.createdMs = nowMs;
    fresh.order = nextOrder_++;
    copyText(fresh.id, sizeof(fresh.id), update.id);
    copyText(fresh.label, sizeof(fresh.label), update.id);
  }
  Lane &lane = lanes_[slot];
  const bool wasFinished = lane.finished();

  if (update.label != nullptr && update.label[0] != '\0') {
    copyText(lane.label, sizeof(lane.label), update.label);
  }
  if (update.note != nullptr) {
    copyText(lane.note, sizeof(lane.note), update.note);
  }

  LaneState next = lane.state;
  if (update.hasValue) {
    if (update.hasMax) {
      lane.max = update.max;
    }
    lane.determinate = true;
    lane.value = update.value > lane.max ? lane.max : update.value;
    next = lane.value >= lane.max ? LaneState::Done : LaneState::Running;
  }
  if (update.hasState) {
    next = update.state;  // an explicit state wins (waiting, failed, done early)
  }
  const bool nowFinished = next == LaneState::Done || next == LaneState::Failed;

  // The same id used again after DONE / FAILED is a new run: restart its clock.
  if (!created && wasFinished && !nowFinished) {
    lane.createdMs = nowMs;
    lane.sampleCount = 0;
    lane.sampleHead = 0;
  }
  if (update.hasValue) {
    pushSample(lane, nowMs, lane.value);
  }

  lane.state = next;
  lane.updatedMs = nowMs;
  lane.stallAlerted = false;
  // Also true for a lane created already finished (a job that only reports
  // its result): a new lane starts out Running.
  if (nowFinished && !wasFinished) {
    lane.finishedMs = nowMs;
    result.event = next == LaneState::Done ? MeterEvent::Done : MeterEvent::Failed;
  }

  result.outcome = created ? MeterOutcome::Created : MeterOutcome::Updated;
  result.lane = slot;
  return result;
}

MeterTick MeterBoard::tick(uint32_t nowMs) {
  MeterTick tick;
  for (size_t i = 0; i < kMaxMeters; ++i) {
    Lane &lane = lanes_[i];
    if (!lane.used) {
      continue;
    }
    if (lane.finished()) {
      if (elapsedMs(nowMs, lane.finishedMs) >= kMeterFinishedLingerMs) {
        lane = Lane{};
        tick.changed = true;
      }
      continue;
    }
    const uint32_t silentMs = elapsedMs(nowMs, lane.updatedMs);
    if (silentMs >= kMeterAbandonMs) {
      lane = Lane{};
      tick.changed = true;
      continue;
    }
    if (tick.stalledLane < 0 && !lane.stallAlerted && silentMs >= kStallAlertMs) {
      lane.stallAlerted = true;
      tick.stalledLane = static_cast<int>(i);
    }
  }
  return tick;
}

bool MeterBoard::clearInactive(uint32_t nowMs) {
  bool removed = false;
  for (Lane &lane : lanes_) {
    if (lane.used && (lane.finished() || isStale(lane, nowMs))) {
      lane = Lane{};
      removed = true;
    }
  }
  return removed;
}

void MeterBoard::clear() {
  for (Lane &lane : lanes_) {
    lane = Lane{};
  }
}

size_t MeterBoard::count() const {
  size_t total = 0;
  for (const Lane &lane : lanes_) {
    total += lane.used ? 1 : 0;
  }
  return total;
}

const Lane *MeterBoard::displayLane(size_t index) const {
  // Selection by creation order; kMaxMeters is tiny, so no sorting buffer.
  uint32_t previousOrder = 0;
  const Lane *found = nullptr;
  for (size_t rank = 0; rank <= index; ++rank) {
    found = nullptr;
    for (const Lane &lane : lanes_) {
      if (lane.used && lane.order > previousOrder && (found == nullptr || lane.order < found->order)) {
        found = &lane;
      }
    }
    if (found == nullptr) {
      return nullptr;
    }
    previousOrder = found->order;
  }
  return found;
}

bool MeterBoard::isStale(const Lane &lane, uint32_t nowMs) {
  return lane.used && !lane.finished() && elapsedMs(nowMs, lane.updatedMs) >= kMeterStaleMs;
}

uint32_t MeterBoard::elapsedSeconds(const Lane &lane, uint32_t nowMs) {
  const uint32_t endMs = lane.finished() ? lane.finishedMs : nowMs;
  return (endMs - lane.createdMs) / 1000u;
}

int MeterBoard::percent(const Lane &lane) {
  if (!lane.determinate || lane.max <= 0.0f) {
    return -1;
  }
  const float ratio = lane.value / lane.max;
  if (ratio <= 0.0f) {
    return 0;
  }
  if (ratio >= 1.0f) {
    return 100;
  }
  return static_cast<int>(ratio * 100.0f);
}

bool MeterBoard::etaSeconds(const Lane &lane, uint32_t nowMs, uint32_t &seconds) {
  if (!lane.used || !lane.determinate || lane.finished() || lane.sampleCount < 2 ||
      isStale(lane, nowMs)) {
    return false;
  }
  const EtaSample &first = oldestSample(lane);
  const EtaSample &last = newestSample(lane);
  const float progressed = last.value - first.value;
  const uint32_t spanMs = last.tMs - first.tMs;
  if (progressed <= 0.0f || spanMs == 0) {
    return false;
  }
  const double remainingMs = static_cast<double>(lane.max - last.value) *
                             static_cast<double>(spanMs) / static_cast<double>(progressed);
  const double sinceUpdateMs = static_cast<double>(nowMs - last.tMs);
  double leftMs = remainingMs - sinceUpdateMs;
  if (leftMs < 0.0) {
    leftMs = 0.0;
  }
  if (leftMs > 4.0e9) {
    return false;  // weeks away: not a number worth showing
  }
  seconds = static_cast<uint32_t>((leftMs + 500.0) / 1000.0);
  return true;
}

void MeterBoard::formatStatus(const Lane &lane, uint32_t nowMs, char *out, size_t cap) {
  if (out == nullptr || cap == 0) {
    return;
  }
  char duration[16];
  if (lane.state == LaneState::Done) {
    formatDuration(elapsedSeconds(lane, nowMs), duration, sizeof(duration));
    std::snprintf(out, cap, "DONE IN %s", duration);
    return;
  }
  if (lane.state == LaneState::Failed) {
    formatDuration(elapsedSeconds(lane, nowMs), duration, sizeof(duration));
    std::snprintf(out, cap, "FAILED AFTER %s", duration);
    return;
  }

  const bool stale = isStale(lane, nowMs);
  if (stale) {
    formatDuration((nowMs - lane.updatedMs) / 1000u, duration, sizeof(duration));
  }
  if (lane.determinate && lane.state == LaneState::Running) {
    const int pct = percent(lane);
    uint32_t eta = 0;
    if (stale) {
      std::snprintf(out, cap, "%d%% - NO UPDATE %s", pct, duration);
    } else if (etaSeconds(lane, nowMs, eta)) {
      formatDuration(eta, duration, sizeof(duration));
      std::snprintf(out, cap, "%d%% - %s LEFT", pct, duration);
    } else {
      std::snprintf(out, cap, "%d%%", pct);
    }
    return;
  }

  // A state lane (or a determinate lane told to wait): the word and how long.
  const char *word = lane.state == LaneState::Waiting ? "WAITING" : "RUNNING";
  if (stale) {
    std::snprintf(out, cap, "%s - NO UPDATE %s", word, duration);
  } else {
    formatDuration(elapsedSeconds(lane, nowMs), duration, sizeof(duration));
    std::snprintf(out, cap, "%s %s", word, duration);
  }
}

}  // namespace lab::pager
