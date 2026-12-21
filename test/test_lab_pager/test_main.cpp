#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "lab/core/TinyText.h"
#include "lab/pager/core/AccessKey.h"
#include "lab/pager/core/AskState.h"
#include "lab/pager/core/ChimeLimiter.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/FlipDetector.h"
#include "lab/pager/core/MessageQueue.h"
#include "lab/pager/core/MeterBoard.h"
#include "lab/pager/core/PagerStrings.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/Presenter.h"
#include "lab/pager/core/ReconnectTimer.h"
#include "lab/pager/core/SampleWatchdog.h"
#include "lab/pager/core/StatusJson.h"
#include "lab/pager/core/UrlCodec.h"
#include "lab/pager/core/WordPacer.h"

// Host self-check for the Pager's Arduino-free logic (src/lab/pager/core).
// Nothing here touches Wi-Fi, the IMU, the speaker or the SD card.

using namespace lab::pager;

namespace {

constexpr uint32_t kSampleMs = 8;  // MotionSensor::kSamplePeriodMs
constexpr uint32_t kEpoch = 1800000000u;  // a valid clock (2027)

// A canary-guarded buffer: writes past `size` are caught by the test.
struct Guarded {
  static constexpr size_t kCapacity = 1024;
  static constexpr unsigned char kCanary = 0xA5;
  char data[kCapacity + 16];
  size_t size;

  explicit Guarded(size_t usable) : size(usable) {
    std::memset(data, kCanary, sizeof(data));
  }
  bool intact() const {
    for (size_t i = size; i < sizeof(data); ++i) {
      if (static_cast<unsigned char>(data[i]) != kCanary) {
        return false;
      }
    }
    return true;
  }
};

// Everything the Presenter needs, with a clock the test moves by hand.
struct Rig {
  MessageQueue queue;
  MeterBoard meters;
  AskState ask;
  Presenter presenter{queue, meters, ask};
  uint32_t now = 1000;
  int chimes = 0;
  int urgents = 0;
  int ticks = 0;
  int confirms = 0;
  int successes = 0;
  int errors = 0;
  int dones = 0;

  Rig() { presenter.reset(now); }

  void drainCues() {
    lab::core::Cue cue;
    while (presenter.takeCue(cue)) {
      switch (cue) {
        case lab::core::Cue::Chime: ++chimes; break;
        case lab::core::Cue::Urgent: ++urgents; break;
        case lab::core::Cue::Tick: ++ticks; break;
        case lab::core::Cue::Confirm: ++confirms; break;
        case lab::core::Cue::Success: ++successes; break;
        case lab::core::Cue::Error: ++errors; break;
        case lab::core::Cue::Done: ++dones; break;
        default: TEST_FAIL_MESSAGE("a cue outside the Pager's palette"); break;
      }
    }
  }
  void tick() {
    presenter.tick(now, kEpoch + now / 1000, 300);
    drainCues();
  }
  // Advances the clock in loop-sized steps, ticking as the firmware would.
  void run(uint32_t durationMs, uint32_t stepMs = 20) {
    const uint32_t end = now + durationMs;
    while (now < end) {
      now += stepMs;
      tick();
    }
  }
  uint16_t say(const char *text, Priority priority = Priority::Normal, const char *title = "") {
    const uint16_t id = presenter.postMessage(priority, title, text, now, kEpoch + now / 1000);
    tick();
    return id;
  }
  void tap(int x = 100) {
    presenter.onTap(x, now);
    tick();
  }
  MeterResult meter(const MeterUpdate &update) {
    const MeterResult result = presenter.updateMeter(update, now, kEpoch + now / 1000);
    tick();
    return result;
  }
};

MeterUpdate valueUpdate(const char *id, float value, float max) {
  MeterUpdate update;
  update.id = id;
  update.hasValue = true;
  update.value = value;
  update.hasMax = true;
  update.max = max;
  return update;
}

MeterUpdate stateUpdate(const char *id, LaneState state) {
  MeterUpdate update;
  update.id = id;
  update.hasState = true;
  update.state = state;
  return update;
}

MeterUpdate removeUpdate(const char *id) {
  MeterUpdate update;
  update.id = id;
  update.remove = true;
  return update;
}

}  // namespace

void setUp() {}
void tearDown() {}

bool hasLane(const MeterBoard &board, const char *id) {
  for (size_t i = 0; i < kMaxMeters; ++i) {
    const Lane *lane = board.displayLane(i);
    if (lane != nullptr && std::strcmp(lane->id, id) == 0) {
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// MessageQueue
// ---------------------------------------------------------------------------

void test_queue_hands_out_urgent_first_then_oldest() {
  MessageQueue queue;
  const uint16_t first = queue.push(Priority::Normal, "", "one", 10, 0);
  const uint16_t second = queue.push(Priority::Normal, "", "two", 20, 0);
  const uint16_t urgent = queue.push(Priority::Urgent, "", "fire", 30, 0);
  queue.push(Priority::Quiet, "", "fyi", 40, 0);

  TEST_ASSERT_EQUAL_UINT(4, queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(3, queue.pendingCount());  // quiet never becomes a card
  TEST_ASSERT_EQUAL_UINT(1, queue.pendingCount(Priority::Urgent));

  Message *next = queue.nextPending();
  TEST_ASSERT_NOT_NULL(next);
  TEST_ASSERT_EQUAL_UINT16(urgent, next->id);
  next->pending = false;

  next = queue.nextPending();
  TEST_ASSERT_EQUAL_UINT16(first, next->id);
  next->pending = false;
  next = queue.nextPending();
  TEST_ASSERT_EQUAL_UINT16(second, next->id);
  next->pending = false;
  TEST_ASSERT_NULL(queue.nextPending());
  TEST_ASSERT_EQUAL_UINT(4, queue.unreadCount());  // shown is not the same as read
}

void test_queue_urgent_only_skips_normal() {
  MessageQueue queue;
  queue.push(Priority::Normal, "", "one", 10, 0);
  TEST_ASSERT_NULL(queue.nextPending(true));
  const uint16_t urgent = queue.push(Priority::Urgent, "", "fire", 20, 0);
  TEST_ASSERT_EQUAL_UINT16(urgent, queue.nextPending(true)->id);
}

void test_queue_unread_count_and_mark_all_read() {
  MessageQueue queue;
  queue.push(Priority::Normal, "", "one", 10, 0);
  const uint16_t second = queue.push(Priority::Urgent, "", "two", 20, 0);
  TEST_ASSERT_EQUAL_UINT(2, queue.unreadCount());
  queue.find(second)->unread = false;
  TEST_ASSERT_EQUAL_UINT(1, queue.unreadCount());
  queue.markAllRead();
  TEST_ASSERT_EQUAL_UINT(0, queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(0, queue.pendingCount());
  TEST_ASSERT_EQUAL_UINT(2, queue.count());
}

void test_queue_history_ring_wraps_at_twenty() {
  MessageQueue queue;
  char text[16];
  uint16_t ids[25] = {};
  for (int i = 0; i < 25; ++i) {
    std::snprintf(text, sizeof(text), "msg %d", i);
    ids[i] = queue.push(Priority::Normal, "", text, static_cast<uint32_t>(i), 0);
  }
  TEST_ASSERT_EQUAL_UINT(kHistorySize, queue.count());
  TEST_ASSERT_EQUAL_UINT(20, kHistorySize);
  TEST_ASSERT_EQUAL_STRING("msg 24", queue.newest(0)->text);
  TEST_ASSERT_EQUAL_STRING("msg 5", queue.newest(19)->text);
  TEST_ASSERT_NULL(queue.newest(20));
  TEST_ASSERT_NULL(queue.find(ids[4]));   // overwritten
  TEST_ASSERT_NOT_NULL(queue.find(ids[5]));
  TEST_ASSERT_NULL(queue.find(0));
  // The oldest survivor is the next card.
  TEST_ASSERT_EQUAL_UINT16(ids[5], queue.nextPending()->id);

  queue.clear();
  TEST_ASSERT_EQUAL_UINT(0, queue.count());
  TEST_ASSERT_NULL(queue.newest(0));
  const uint16_t after = queue.push(Priority::Normal, "", "again", 0, 0);
  TEST_ASSERT_TRUE(after > ids[24]);  // ids are never reused after a clear
}

void test_queue_clamps_long_text_and_title() {
  MessageQueue queue;
  char longText[kMaxMessageChars + 50];
  std::memset(longText, 'x', sizeof(longText) - 1);
  longText[sizeof(longText) - 1] = '\0';
  const uint16_t id = queue.push(Priority::Normal, longText, longText, 0, 0);
  const Message *message = queue.find(id);
  TEST_ASSERT_EQUAL_UINT(kMaxMessageChars, std::strlen(message->text));
  TEST_ASSERT_EQUAL_UINT(kMaxTitleChars, std::strlen(message->title));
}

void test_queue_restore_is_read_and_logged() {
  MessageQueue queue;
  queue.restore(Priority::Urgent, "old", "from the log", kEpoch);
  TEST_ASSERT_EQUAL_UINT(1, queue.count());
  TEST_ASSERT_EQUAL_UINT(0, queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(0, queue.pendingCount());
  TEST_ASSERT_NULL(queue.nextUnlogged());
  const uint16_t fresh = queue.push(Priority::Normal, "", "new", 5, 0);
  TEST_ASSERT_EQUAL_UINT16(fresh, queue.nextUnlogged()->id);
}

void test_message_age_only_when_known() {
  MessageQueue queue;
  queue.restore(Priority::Normal, "", "old with clock", kEpoch);
  queue.restore(Priority::Normal, "", "old without clock", 0);
  const uint16_t live = queue.push(Priority::Normal, "", "live", 60000, 0);
  uint32_t seconds = 0;

  TEST_ASSERT_TRUE(messageAgeSeconds(*queue.find(live), 180000, 0, seconds));
  TEST_ASSERT_EQUAL_UINT32(120, seconds);  // this session: by millis, clock or not

  TEST_ASSERT_TRUE(messageAgeSeconds(*queue.newest(2), 0, kEpoch + 3600, seconds));
  TEST_ASSERT_EQUAL_UINT32(3600, seconds);
  TEST_ASSERT_FALSE(messageAgeSeconds(*queue.newest(2), 0, 0, seconds));         // no clock now
  TEST_ASSERT_FALSE(messageAgeSeconds(*queue.newest(2), 0, kEpoch - 5, seconds));  // clock went back
  TEST_ASSERT_FALSE(messageAgeSeconds(*queue.newest(1), 0, kEpoch, seconds));     // no clock then
}

void test_priority_parsing() {
  Priority priority = Priority::Normal;
  TEST_ASSERT_TRUE(parsePriority("urgent", priority));
  TEST_ASSERT_TRUE(priority == Priority::Urgent);
  TEST_ASSERT_TRUE(parsePriority("QUIET", priority));
  TEST_ASSERT_TRUE(priority == Priority::Quiet);
  TEST_ASSERT_TRUE(parsePriority("Normal", priority));
  TEST_ASSERT_FALSE(parsePriority("loud", priority));
  TEST_ASSERT_FALSE(parsePriority("", priority));
  TEST_ASSERT_FALSE(parsePriority(nullptr, priority));
}

void test_log_line_round_trip() {
  MessageQueue queue;
  const uint16_t id = queue.push(Priority::Urgent, "CI", "build 42 failed on main", 0, kEpoch);
  char line[kLogLineMax];
  const size_t length = formatLogLine(*queue.find(id), line, sizeof(line));
  TEST_ASSERT_TRUE(length > 0);
  TEST_ASSERT_EQUAL_CHAR('\n', line[length - 1]);
  TEST_ASSERT_EQUAL_STRING("1800000000\turgent\tCI\tbuild 42 failed on main\n", line);

  LogRecord record;
  TEST_ASSERT_TRUE(parseLogLine(line, record));
  TEST_ASSERT_EQUAL_UINT32(kEpoch, record.epoch);
  TEST_ASSERT_TRUE(record.priority == Priority::Urgent);
  TEST_ASSERT_EQUAL_STRING("CI", record.title);
  TEST_ASSERT_EQUAL_STRING("build 42 failed on main", record.text);
}

void test_log_line_longest_message_fits_and_empty_title() {
  MessageQueue queue;
  char longText[kMaxMessageChars + 1];
  std::memset(longText, 'w', kMaxMessageChars);
  longText[kMaxMessageChars] = '\0';
  char longTitle[kMaxTitleChars + 1];
  std::memset(longTitle, 't', kMaxTitleChars);
  longTitle[kMaxTitleChars] = '\0';
  const uint16_t id = queue.push(Priority::Normal, longTitle, longText, 0, 4294967295u);
  char line[kLogLineMax];
  TEST_ASSERT_TRUE(formatLogLine(*queue.find(id), line, sizeof(line)) > 0);
  LogRecord record;
  TEST_ASSERT_TRUE(parseLogLine(line, record));
  TEST_ASSERT_EQUAL_UINT(kMaxMessageChars, std::strlen(record.text));

  char tiny[20];
  TEST_ASSERT_EQUAL_UINT(0, formatLogLine(*queue.find(id), tiny, sizeof(tiny)));

  TEST_ASSERT_TRUE(parseLogLine("0\tquiet\t\thello\r\n", record));
  TEST_ASSERT_EQUAL_UINT32(0, record.epoch);
  TEST_ASSERT_EQUAL_STRING("", record.title);
  TEST_ASSERT_EQUAL_STRING("hello", record.text);
}

void test_log_line_rejects_damage() {
  LogRecord record;
  TEST_ASSERT_FALSE(parseLogLine(nullptr, record));
  TEST_ASSERT_FALSE(parseLogLine("", record));
  TEST_ASSERT_FALSE(parseLogLine("ld on main", record));             // tail of a cut line
  TEST_ASSERT_FALSE(parseLogLine("12\tnormal\ttitle", record));      // no text field
  TEST_ASSERT_FALSE(parseLogLine("12\tnormal\ttitle\t", record));    // empty text
  TEST_ASSERT_FALSE(parseLogLine("12\tloud\ttitle\ttext", record));  // unknown priority
  TEST_ASSERT_FALSE(parseLogLine("x12\tnormal\tt\ttext", record));
  TEST_ASSERT_FALSE(parseLogLine("99999999999\tnormal\tt\ttext", record));  // epoch overflow
  TEST_ASSERT_FALSE(parseLogLine("4294967296\tnormal\tt\ttext", record));
  // Over-long fields are clamped, not overrun.
  char line[1400];
  std::memset(line, 'a', sizeof(line));
  std::memcpy(line, "5\tnormal\t", 9);
  line[700] = '\t';
  line[sizeof(line) - 1] = '\0';
  TEST_ASSERT_TRUE(parseLogLine(line, record));
  TEST_ASSERT_EQUAL_UINT(kMaxTitleChars, std::strlen(record.title));
  TEST_ASSERT_EQUAL_UINT(kMaxMessageChars, std::strlen(record.text));
}

// ---------------------------------------------------------------------------
// MeterBoard
// ---------------------------------------------------------------------------

void test_meter_create_update_and_label() {
  MeterBoard board;
  MeterUpdate update = valueUpdate("train", 14, 50);
  update.label = "TRAIN";
  update.note = "LOSS 0.03";
  MeterResult result = board.update(update, 1000);
  TEST_ASSERT_TRUE(result.outcome == MeterOutcome::Created);
  TEST_ASSERT_TRUE(result.event == MeterEvent::None);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  const Lane *lane = board.displayLane(0);
  TEST_ASSERT_NOT_NULL(lane);
  TEST_ASSERT_EQUAL_STRING("TRAIN", lane->label);
  TEST_ASSERT_EQUAL_STRING("LOSS 0.03", lane->note);
  TEST_ASSERT_EQUAL_INT(28, MeterBoard::percent(*lane));
  TEST_ASSERT_TRUE(lane->determinate);

  // A later update may leave max, label and note out: they are kept.
  MeterUpdate next;
  next.id = "train";
  next.hasValue = true;
  next.value = 25;
  result = board.update(next, 2000);
  TEST_ASSERT_TRUE(result.outcome == MeterOutcome::Updated);
  TEST_ASSERT_EQUAL_INT(50, MeterBoard::percent(*board.displayLane(0)));
  TEST_ASSERT_EQUAL_STRING("TRAIN", board.displayLane(0)->label);
  TEST_ASSERT_EQUAL_STRING("LOSS 0.03", board.displayLane(0)->note);
  TEST_ASSERT_EQUAL_UINT(1, board.count());

  // Without a label the id is the label.
  board.update(valueUpdate("eval", 1, 4), 3000);
  TEST_ASSERT_EQUAL_STRING("eval", board.displayLane(1)->label);
  TEST_ASSERT_NULL(board.displayLane(2));
}

void test_meter_rejects_bad_requests() {
  MeterBoard board;
  MeterUpdate update;
  TEST_ASSERT_TRUE(board.update(update, 0).outcome == MeterOutcome::Invalid);  // no id
  update.id = "job";
  TEST_ASSERT_TRUE(board.update(update, 0).outcome == MeterOutcome::Invalid);  // nothing to show
  update.hasValue = true;
  update.value = 3;
  MeterResult result = board.update(update, 0);  // v without max on a new lane
  TEST_ASSERT_TRUE(result.outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(std::strlen(result.reason) > 0);
  TEST_ASSERT_TRUE(board.update(valueUpdate("job", 1, 0), 0).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(board.update(valueUpdate("job", 1, -5), 0).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(board.update(valueUpdate("job", -3, 10), 0).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(board.update(valueUpdate("job", NAN, 10), 0).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(board.update(valueUpdate("job", 1, INFINITY), 0).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_TRUE(board.update(valueUpdate("an-id-that-is-too-long", 1, 2), 0).outcome ==
                   MeterOutcome::Invalid);
  TEST_ASSERT_EQUAL_UINT(0, board.count());  // nothing was created or evicted by any of them
}

void test_meter_remove_with_v_minus_one() {
  MeterBoard board;
  board.update(valueUpdate("a", 1, 10), 0);
  board.update(valueUpdate("b", 1, 10), 0);
  TEST_ASSERT_TRUE(board.update(removeUpdate("a"), 10).outcome == MeterOutcome::Removed);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  TEST_ASSERT_EQUAL_STRING("b", board.displayLane(0)->id);
  TEST_ASSERT_TRUE(board.update(removeUpdate("a"), 20).outcome == MeterOutcome::NotFound);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
}

void test_meter_eviction_prefers_least_recent_finished() {
  MeterBoard board;
  const char *ids[] = {"a", "b", "c", "d", "e"};
  for (size_t i = 0; i < kMaxMeters; ++i) {
    board.update(valueUpdate(ids[i], 1, 10), 1000 + static_cast<uint32_t>(i) * 1000);
  }
  TEST_ASSERT_EQUAL_UINT(kMaxMeters, board.count());
  board.update(stateUpdate("c", LaneState::Done), 7000);  // finished
  board.update(stateUpdate("d", LaneState::Done), 8000);  // finished, later
  board.update(valueUpdate("a", 2, 10), 9000);             // running, recent

  // A new lane evicts the Done lane updated longest ago: c, then d.
  TEST_ASSERT_TRUE(board.update(valueUpdate("f", 1, 10), 10000).outcome == MeterOutcome::Created);
  TEST_ASSERT_FALSE(hasLane(board, "c"));
  TEST_ASSERT_TRUE(hasLane(board, "d"));
  board.update(valueUpdate("g", 1, 10), 11000);
  TEST_ASSERT_FALSE(hasLane(board, "d"));
  // No Done lane left: the least recently updated Running lane goes (b, 2000).
  board.update(valueUpdate("h", 1, 10), 12000);
  TEST_ASSERT_FALSE(hasLane(board, "b"));
  TEST_ASSERT_TRUE(hasLane(board, "a") && hasLane(board, "e") && hasLane(board, "h"));
  TEST_ASSERT_EQUAL_UINT(kMaxMeters, board.count());
}

void test_meter_eta_is_linear_within_five_percent() {
  MeterBoard board;
  // One step a minute, 14 of 50 done: 36 minutes left.
  uint32_t now = 0;
  for (int step = 0; step <= 14; ++step) {
    now = static_cast<uint32_t>(step) * 60000u;
    board.update(valueUpdate("train", static_cast<float>(step), 50), now);
  }
  uint32_t eta = 0;
  const Lane *lane = board.displayLane(0);
  TEST_ASSERT_TRUE(MeterBoard::etaSeconds(*lane, now, eta));
  TEST_ASSERT_FLOAT_WITHIN(36.0f * 60.0f * 0.05f, 36.0f * 60.0f, static_cast<float>(eta));

  // Between updates it counts down.
  TEST_ASSERT_TRUE(MeterBoard::etaSeconds(*lane, now + 30000, eta));
  TEST_ASSERT_FLOAT_WITHIN(36.0f * 60.0f * 0.05f, 35.5f * 60.0f, static_cast<float>(eta));

  char status[40];
  MeterBoard::formatStatus(*lane, now, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("28% - 36M LEFT", status);

  // Uneven update spacing with the same average rate gives the same answer.
  MeterBoard uneven;
  const uint32_t times[] = {0, 10000, 130000, 180000, 420000, 600000};
  for (uint32_t t : times) {
    uneven.update(valueUpdate("job", static_cast<float>(t) / 60000.0f, 100), t);
  }
  TEST_ASSERT_TRUE(MeterBoard::etaSeconds(*uneven.displayLane(0), 600000, eta));
  TEST_ASSERT_FLOAT_WITHIN(90.0f * 60.0f * 0.05f, 90.0f * 60.0f, static_cast<float>(eta));
}

void test_meter_eta_unknown_cases() {
  MeterBoard board;
  uint32_t eta = 0;
  board.update(valueUpdate("one", 5, 50), 0);
  TEST_ASSERT_FALSE(MeterBoard::etaSeconds(*board.displayLane(0), 1000, eta));  // one sample
  board.update(valueUpdate("one", 5, 50), 60000);
  TEST_ASSERT_FALSE(MeterBoard::etaSeconds(*board.displayLane(0), 60000, eta));  // no progress
  char status[40];
  MeterBoard::formatStatus(*board.displayLane(0), 60000, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("10%", status);

  board.update(stateUpdate("state", LaneState::Running), 0);
  TEST_ASSERT_FALSE(MeterBoard::etaSeconds(*board.displayLane(1), 1000, eta));
  TEST_ASSERT_EQUAL_INT(-1, MeterBoard::percent(*board.displayLane(1)));
}

void test_meter_done_detection_and_duration() {
  MeterBoard board;
  board.update(valueUpdate("train", 0, 50), 0);
  MeterResult result = board.update(valueUpdate("train", 49, 50), 60000);
  TEST_ASSERT_TRUE(result.event == MeterEvent::None);
  const uint32_t doneAt = 72u * 60000u;
  result = board.update(valueUpdate("train", 50, 50), doneAt);
  TEST_ASSERT_TRUE(result.event == MeterEvent::Done);
  const Lane *lane = board.displayLane(0);
  TEST_ASSERT_TRUE(lane->state == LaneState::Done);
  TEST_ASSERT_TRUE(lane->finished());

  char status[40];
  MeterBoard::formatStatus(*lane, doneAt + 500000, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("DONE IN 1H 12M", status);  // frozen at the finish

  // Repeating the final update does not announce it again.
  result = board.update(valueUpdate("train", 50, 50), doneAt + 1000);
  TEST_ASSERT_TRUE(result.event == MeterEvent::None);
  // Overshoot is clamped and still done.
  MeterBoard over;
  TEST_ASSERT_TRUE(over.update(valueUpdate("x", 80, 50), 0).event == MeterEvent::Done);
  TEST_ASSERT_EQUAL_INT(100, MeterBoard::percent(*over.displayLane(0)));

  // state=done finishes early; state=failed reports failure.
  MeterBoard early;
  early.update(valueUpdate("a", 3, 50), 0);
  TEST_ASSERT_TRUE(early.update(stateUpdate("a", LaneState::Done), 5000).event == MeterEvent::Done);
  early.update(stateUpdate("b", LaneState::Running), 0);
  TEST_ASSERT_TRUE(early.update(stateUpdate("b", LaneState::Failed), 180000).event ==
                   MeterEvent::Failed);
  MeterBoard::formatStatus(*early.displayLane(1), 999999, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("FAILED AFTER 3M", status);
}

void test_meter_restart_after_done_is_a_new_run() {
  MeterBoard board;
  board.update(stateUpdate("build", LaneState::Running), 0);
  board.update(stateUpdate("build", LaneState::Done), 60000);
  MeterResult result = board.update(stateUpdate("build", LaneState::Running), 500000);
  TEST_ASSERT_TRUE(result.outcome == MeterOutcome::Updated);
  TEST_ASSERT_EQUAL_UINT32(10, MeterBoard::elapsedSeconds(*board.displayLane(0), 510000));
  TEST_ASSERT_TRUE(board.update(stateUpdate("build", LaneState::Done), 520000).event ==
                   MeterEvent::Done);
}

void test_meter_indeterminate_lane_keeps_elapsed_time() {
  MeterBoard board;
  board.update(stateUpdate("deploy", LaneState::Running), 0);
  board.update(stateUpdate("deploy", LaneState::Waiting), 5u * 60000u);
  board.update(stateUpdate("deploy", LaneState::Running), 9u * 60000u);
  const Lane *lane = board.displayLane(0);
  TEST_ASSERT_FALSE(lane->determinate);
  // 12 minutes since the lane appeared, not since its last state change.
  TEST_ASSERT_EQUAL_UINT32(12 * 60, MeterBoard::elapsedSeconds(*lane, 12u * 60000u));
  char status[40];
  MeterBoard::formatStatus(*lane, 12u * 60000u, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("RUNNING 12:00", status);  // M:SS under an hour

  board.update(stateUpdate("deploy", LaneState::Waiting), 12u * 60000u);
  MeterBoard::formatStatus(*board.displayLane(0), 13u * 60000u, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("WAITING 13:00", status);
}

void test_meter_stale_then_exactly_one_stall_alert() {
  MeterBoard board;
  board.update(valueUpdate("train", 5, 50), 0);
  uint32_t now = 0;
  int alerts = 0;
  bool wasStaleBeforeAlert = false;
  for (; now < kStallAlertMs + 20u * 60000u; now += 1000) {
    const MeterTick tick = board.tick(now);
    if (tick.stalledLane >= 0) {
      ++alerts;
      wasStaleBeforeAlert = MeterBoard::isStale(board.lane(static_cast<size_t>(tick.stalledLane)), now - 1000);
      TEST_ASSERT_TRUE(now >= kStallAlertMs);
      TEST_ASSERT_TRUE(now < kStallAlertMs + 2000);
    }
    const Lane *lane = board.displayLane(0);
    TEST_ASSERT_NOT_NULL(lane);
    TEST_ASSERT_EQUAL(now >= kMeterStaleMs, MeterBoard::isStale(*lane, now));
  }
  TEST_ASSERT_EQUAL_INT(1, alerts);
  TEST_ASSERT_TRUE(wasStaleBeforeAlert);
  TEST_ASSERT_TRUE(kMeterStaleMs < kStallAlertMs);

  char status[40];
  MeterBoard::formatStatus(*board.displayLane(0), 14u * 60000u, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("10% - NO UPDATE 14M", status);

  // An update revives the lane; a second silence alerts once more.
  board.update(valueUpdate("train", 6, 50), now);
  TEST_ASSERT_FALSE(MeterBoard::isStale(*board.displayLane(0), now));
  const uint32_t revivedAt = now;
  for (; now < revivedAt + kStallAlertMs + 60000u; now += 1000) {
    alerts += board.tick(now).stalledLane >= 0 ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(2, alerts);
}

void test_meter_finished_and_abandoned_lanes_leave() {
  MeterBoard board;
  board.update(stateUpdate("quick", LaneState::Done), 0);
  board.update(valueUpdate("lost", 1, 10), 0);
  TEST_ASSERT_FALSE(board.tick(kMeterFinishedLingerMs - 1).changed);
  TEST_ASSERT_TRUE(board.tick(kMeterFinishedLingerMs).changed);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  board.tick(kStallAlertMs);
  TEST_ASSERT_FALSE(board.tick(kMeterAbandonMs - 1).changed);
  TEST_ASSERT_TRUE(board.tick(kMeterAbandonMs).changed);
  TEST_ASSERT_EQUAL_UINT(0, board.count());
  // A finished lane never raises a stall.
  board.update(stateUpdate("done", LaneState::Failed), 0);
  TEST_ASSERT_EQUAL_INT(-1, board.tick(kMeterFinishedLingerMs - 1).stalledLane);
}

void test_meter_clear_inactive_keeps_running_lanes() {
  MeterBoard board;
  board.update(stateUpdate("done", LaneState::Done), 0);
  board.update(valueUpdate("stale", 1, 10), 0);
  board.update(valueUpdate("live", 1, 10), kMeterStaleMs);
  TEST_ASSERT_TRUE(board.clearInactive(kMeterStaleMs + 10));
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  TEST_ASSERT_EQUAL_STRING("live", board.displayLane(0)->id);
  TEST_ASSERT_FALSE(board.clearInactive(kMeterStaleMs + 20));
}

// `bar run` posts state=running again every 4 minutes for as long as the
// command runs; that is what keeps a healthy long job from looking dead.
void test_meter_state_lane_with_a_heartbeat_never_stalls() {
  MeterBoard board;
  board.update(stateUpdate("train", LaneState::Running), 0);
  const uint32_t heartbeatMs = 240000;
  const uint32_t twoHoursMs = 2u * 3600000u;
  TEST_ASSERT_TRUE(heartbeatMs < kMeterStaleMs);
  int alerts = 0;
  for (uint32_t now = 1000; now < twoHoursMs; now += 1000) {
    if (now % heartbeatMs == 0) {
      board.update(stateUpdate("train", LaneState::Running), now);
    }
    const MeterTick tick = board.tick(now);
    alerts += tick.stalledLane >= 0 ? 1 : 0;
    TEST_ASSERT_FALSE(tick.changed);
    TEST_ASSERT_FALSE(MeterBoard::isStale(*board.displayLane(0), now));
  }
  TEST_ASSERT_EQUAL_INT(0, alerts);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  char status[40];
  MeterBoard::formatStatus(*board.displayLane(0), twoHoursMs - 60000u, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("RUNNING 1H", status);  // the heartbeat does not restart the clock
  TEST_ASSERT_TRUE(board.update(stateUpdate("train", LaneState::Done), twoHoursMs).event ==
                   MeterEvent::Done);
  MeterBoard::formatStatus(*board.displayLane(0), twoHoursMs + 5000u, status, sizeof(status));
  TEST_ASSERT_EQUAL_STRING("DONE IN 2H", status);
}

// The firmware reads the clock more than once per loop pass, so housekeeping
// can run with a time slightly BEFORE the update it is looking at. That must
// read as "just now", not as 49 days of silence.
void test_meter_tick_older_than_the_update_removes_nothing() {
  MeterBoard board;
  board.update(valueUpdate("train", 14, 50), 5001);
  board.update(stateUpdate("build", LaneState::Done), 6001);
  const MeterTick tick = board.tick(5000);
  TEST_ASSERT_FALSE(tick.changed);
  TEST_ASSERT_EQUAL_INT(-1, tick.stalledLane);
  TEST_ASSERT_EQUAL_UINT(2, board.count());
  TEST_ASSERT_FALSE(MeterBoard::isStale(*board.displayLane(0), 5000));
  // The real timeouts still work afterwards.
  TEST_ASSERT_TRUE(board.tick(6001 + kMeterFinishedLingerMs).changed);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  // A tap clears finished and stale lanes: with the older clock a lane that
  // was updated a moment "later" is not stale ("train", silent since 5001, is).
  board.update(valueUpdate("fresh", 1, 10), 700001);
  TEST_ASSERT_TRUE(board.clearInactive(700000));
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  TEST_ASSERT_EQUAL_STRING("fresh", board.displayLane(0)->id);
}

void test_lane_state_parsing() {
  LaneState state = LaneState::Running;
  TEST_ASSERT_TRUE(parseLaneState("waiting", state));
  TEST_ASSERT_TRUE(state == LaneState::Waiting);
  TEST_ASSERT_TRUE(parseLaneState("DONE", state));
  TEST_ASSERT_TRUE(state == LaneState::Done);
  TEST_ASSERT_TRUE(parseLaneState("Failed", state));
  TEST_ASSERT_TRUE(parseLaneState("running", state));
  TEST_ASSERT_FALSE(parseLaneState("paused", state));
  TEST_ASSERT_FALSE(parseLaneState(nullptr, state));
}

// ---------------------------------------------------------------------------
// UrlCodec (a form body that arrived as "plain")
// ---------------------------------------------------------------------------

void test_url_decodes_percent_and_plus() {
  char out[64];
  const char *in = "hello+world%21%20a%2Bb%3Dc%7e";
  TEST_ASSERT_TRUE(urlDecode(in, std::strlen(in), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("hello world! a+b=c~", out);
  TEST_ASSERT_TRUE(urlDecode("", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  // Only inLen bytes are read, whatever follows.
  TEST_ASSERT_TRUE(urlDecode("abc%41", 3, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc", out);
}

void test_url_clamps_at_five_hundred_characters() {
  char in[1001];
  std::memset(in, 'a', 1000);
  in[1000] = '\0';
  Guarded out(kMaxMessageChars + 1);
  TEST_ASSERT_TRUE(urlDecode(in, 1000, out.data, kMaxMessageChars + 1));
  TEST_ASSERT_EQUAL_UINT(500, std::strlen(out.data));
  TEST_ASSERT_TRUE(out.intact());

  // The clamp counts decoded characters, not input bytes.
  char escaped[3 * 600 + 1];
  for (int i = 0; i < 600; ++i) {
    std::memcpy(escaped + i * 3, "%41", 3);
  }
  escaped[1800] = '\0';
  Guarded second(kMaxMessageChars + 1);
  TEST_ASSERT_TRUE(urlDecode(escaped, 1800, second.data, kMaxMessageChars + 1));
  TEST_ASSERT_EQUAL_UINT(500, std::strlen(second.data));
  TEST_ASSERT_TRUE(second.intact());

  // A small buffer wins over the character clamp.
  Guarded small(8);
  TEST_ASSERT_TRUE(urlDecode(in, 1000, small.data, 8));
  TEST_ASSERT_EQUAL_UINT(7, std::strlen(small.data));
  TEST_ASSERT_TRUE(small.intact());
}

void test_url_rejects_malformed_escapes_without_overrun() {
  const char *bad[] = {"%", "abc%", "abc%4", "%zz", "%4g", "a%g1b", "%00", "ok%2", "%%41"};
  for (const char *in : bad) {
    Guarded out(32);
    out.data[0] = 'X';
    TEST_ASSERT_FALSE_MESSAGE(urlDecode(in, std::strlen(in), out.data, 32), in);
    TEST_ASSERT_EQUAL_STRING("", out.data);
    TEST_ASSERT_TRUE(out.intact());
  }
  // A '%' as the very last counted byte must not look at what follows it.
  char out[16];
  TEST_ASSERT_FALSE(urlDecode("ab%41", 3, out, sizeof(out)));
  TEST_ASSERT_FALSE(urlDecode("ab%41", 4, out, sizeof(out)));
  TEST_ASSERT_TRUE(urlDecode("ab%41", 5, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abA", out);
  // A malformed escape beyond the clamp is still an error, not a silent pass.
  char longBad[600];
  std::memset(longBad, 'a', sizeof(longBad));
  longBad[597] = '%';
  longBad[598] = 'z';
  longBad[599] = '\0';
  char big[kMaxMessageChars + 1];
  TEST_ASSERT_FALSE(urlDecode(longBad, 599, big, sizeof(big)));
  // Degenerate buffers.
  TEST_ASSERT_FALSE(urlDecode("a", 1, nullptr, 10));
  TEST_ASSERT_FALSE(urlDecode("a", 1, out, 0));
}

void test_form_field_lookup() {
  char out[64];
  const char *body = "p=urgent&msg=disk+is+92%25+full&t=NAS";
  TEST_ASSERT_TRUE(formField(body, "msg", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("disk is 92% full", out);
  TEST_ASSERT_TRUE(formField(body, "p", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("urgent", out);
  TEST_ASSERT_TRUE(formField(body, "t", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("NAS", out);
  TEST_ASSERT_FALSE(formField(body, "from", out, sizeof(out)));
  TEST_ASSERT_FALSE(formField(body, "ms", out, sizeof(out)));   // a prefix is not the key
  TEST_ASSERT_FALSE(formField("xmsg=1", "msg", out, sizeof(out)));
  TEST_ASSERT_TRUE(formField("msg=", "msg", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(formField("msg=%4", "msg", out, sizeof(out)));
  TEST_ASSERT_TRUE(startsWithField("msg=hi", "msg"));
  TEST_ASSERT_FALSE(startsWithField("message=hi", "msg"));
  TEST_ASSERT_FALSE(startsWithField("hello msg=hi", "msg"));
  TEST_ASSERT_FALSE(startsWithField(nullptr, "msg"));
}

// ---------------------------------------------------------------------------
// Text folding
// ---------------------------------------------------------------------------

void test_fold_ascii_whitespace_and_trim() {
  char out[64];
  TEST_ASSERT_EQUAL_UINT(11, foldText("  hello \t\r\n  world\n", out, sizeof(out), 500));
  TEST_ASSERT_EQUAL_STRING("hello world", out);
  TEST_ASSERT_EQUAL_UINT(0, foldText(" \n\t ", out, sizeof(out), 500));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_UINT(0, foldText(nullptr, out, sizeof(out), 500));
  // The log uses tab and newline as separators: neither may survive.
  foldText("a\tb\nc\x01" "d\x7f" "e", out, sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("a b c d e", out);
}

void test_fold_typography_latin1_and_unknown() {
  char out[64];
  // Curly quotes, an en dash, an ellipsis and a non-breaking space.
  foldText("\xE2\x80\x9Cit\xE2\x80\x99s\xE2\x80\x9D \xE2\x80\x93 ok\xE2\x80\xA6\xC2\xA0" "x", out,
           sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("\"it's\" - ok... x", out);
  TEST_ASSERT_TRUE(allInTinySet(out));

  // e-acute is kept as its Latin-1 byte (drawn by the serif font).
  foldText("caf\xC3\xA9", out, sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("caf\xE9", out);
  TEST_ASSERT_FALSE(allInTinySet(out));

  // Emoji (with a variation selector), CJK and a run of both: one '?' per run.
  foldText("done \xF0\x9F\x8E\x89\xEF\xB8\x8F\xF0\x9F\x8E\x89 \xE4\xB8\xAD ok", out, sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("done ? ? ok", out);
  // Zero-width characters vanish.
  foldText("a\xE2\x80\x8B" "b", out, sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("ab", out);
}

void test_fold_survives_invalid_utf8() {
  const char *bad[] = {
      "\xC3",              // lead byte at the end
      "abc\xE2\x80",       // truncated three-byte sequence
      "\xF0\x9F\x8E",      // truncated four-byte sequence
      "\xFF\xFE ok",       // never valid
      "\xC0\xAF",          // overlong '/'
      "\xED\xA0\x80",      // surrogate
      "\x80\x80\x80",      // stray continuation bytes
      "caf\xE9 au lait",   // Latin-1 bytes sent as if they were UTF-8
  };
  for (const char *in : bad) {
    Guarded out(32);
    const size_t length = foldText(in, out.data, 32, 500);
    TEST_ASSERT_TRUE(out.intact());
    TEST_ASSERT_EQUAL_UINT(std::strlen(out.data), length);
    for (size_t i = 0; i < length; ++i) {
      const unsigned char byte = static_cast<unsigned char>(out.data[i]);
      TEST_ASSERT_TRUE(byte >= 0x20 && byte <= 0x7E);
    }
  }
  char out[32];
  foldText("caf\xE9 au lait", out, sizeof(out), 500);
  TEST_ASSERT_EQUAL_STRING("caf? au lait", out);
}

void test_fold_clamps_to_max_chars() {
  char in[1200];
  std::memset(in, 'm', sizeof(in) - 1);
  in[sizeof(in) - 1] = '\0';
  Guarded out(kMaxMessageChars + 1);
  TEST_ASSERT_EQUAL_UINT(500, foldText(in, out.data, kMaxMessageChars + 1, kMaxMessageChars));
  TEST_ASSERT_TRUE(out.intact());
  // maxChars below the buffer size, and a buffer below maxChars.
  Guarded small(64);
  TEST_ASSERT_EQUAL_UINT(10, foldText(in, small.data, 64, 10));
  TEST_ASSERT_EQUAL_UINT(63, foldText(in, small.data, 64, 500));
  TEST_ASSERT_TRUE(small.intact());
  // Never ends in a space that was only a separator.
  char tight[8];
  foldText("abc def", tight, sizeof(tight), 4);
  TEST_ASSERT_EQUAL_STRING("abc", tight);
}

bool mapEuroOnly(uint32_t codepoint, uint8_t &byte) {
  if (codepoint == 0x20AC) {
    byte = 0x80;
    return true;
  }
  if (codepoint == 0x0100) {
    byte = '\t';  // a hostile map: must not put a separator in the text
    return true;
  }
  return false;
}

void test_fold_uses_the_firmware_map() {
  char out[32];
  foldText("5 \xE2\x82\xAC \xC4\x80 \xC3\xA9", out, sizeof(out), 500, mapEuroOnly);
  TEST_ASSERT_EQUAL_STRING("5 \x80 ? ?", out);  // with a map, only the map decides
}

void test_tiny_set_and_scale() {
  TEST_ASSERT_TRUE(allInTinySet("BUILD 42: OK (3/3) - 100% done_now?"));
  TEST_ASSERT_FALSE(inTinySet('='));
  TEST_ASSERT_FALSE(inTinySet('@'));
  TEST_ASSERT_FALSE(inTinySet('['));
  TEST_ASSERT_FALSE(inTinySet('~'));
  TEST_ASSERT_FALSE(inTinySet('$'));
  TEST_ASSERT_FALSE(inTinySet('\t'));
  TEST_ASSERT_FALSE(allInTinySet("a=b"));

  TEST_ASSERT_EQUAL_INT(5 * 6 * 18 - 18, tinyTextWidth(5, 18));
  TEST_ASSERT_EQUAL_INT(0, tinyTextWidth(0, 18));
  // Largest scale from 17 down to 4 that fits the 616 px body.
  TEST_ASSERT_EQUAL_INT(17, kTinyScaleMax);
  TEST_ASSERT_EQUAL_INT(616, kLargeTextMaxWidthPx);
  TEST_ASSERT_EQUAL_INT(17, tinyScaleToFit(6, kLargeTextMaxWidthPx, kBodyHeightPx));  // 595 px
  TEST_ASSERT_EQUAL_INT(15, tinyScaleToFit(7, kLargeTextMaxWidthPx, kBodyHeightPx));  // 615 px
  TEST_ASSERT_EQUAL_INT(4, tinyScaleToFit(25, kLargeTextMaxWidthPx, kBodyHeightPx));  // 596 px
  TEST_ASSERT_EQUAL_INT(0, tinyScaleToFit(26, kLargeTextMaxWidthPx, kBodyHeightPx));  // 620 px
  TEST_ASSERT_EQUAL_INT(4, tinyScaleToFit(kMaxTokenChars, kLargeTextMaxWidthPx, kBodyHeightPx));
  // Height can be the limit too, and the range can be narrowed.
  TEST_ASSERT_EQUAL_INT(10, tinyScaleToFit(2, kLargeTextMaxWidthPx, 70));
  TEST_ASSERT_EQUAL_INT(0, tinyScaleToFit(2, kLargeTextMaxWidthPx, 20));
  TEST_ASSERT_EQUAL_INT(0, tinyScaleToFit(25, kLargeTextMaxWidthPx, kBodyHeightPx, 5, 17));
  TEST_ASSERT_EQUAL_INT(17, tinyCharsPerLine(kLargeTextMaxWidthPx, 6));
  TEST_ASSERT_EQUAL_INT(13, tinyCharsPerLine(kLargeTextMaxWidthPx, 8));
  for (size_t chars = 1; chars <= 25; ++chars) {
    const int scale = tinyScaleToFit(chars, kLargeTextMaxWidthPx, 172);
    TEST_ASSERT_TRUE(scale >= kTinyScaleMin && scale <= kTinyScaleMax);
    TEST_ASSERT_TRUE(tinyTextWidth(chars, scale) <= kLargeTextMaxWidthPx);
  }
}

void test_two_line_break_for_a_long_question() {
  // Fits: one line, nothing to break.
  TEST_ASSERT_EQUAL_UINT(8, twoLineBreak("SHIP IT?", 43));
  TEST_ASSERT_EQUAL_UINT(0, twoLineBreak("", 43));
  TEST_ASSERT_EQUAL_UINT(0, twoLineBreak(nullptr, 43));

  // 59 characters, 43 per line: breaks at the last space that fits line one.
  const char *question = "Deploy build 4812 to production now or wait for QA signoff?";
  TEST_ASSERT_EQUAL_UINT(59, std::strlen(question));
  const size_t first = twoLineBreak(question, 43);
  TEST_ASSERT_TRUE(first <= 43);
  TEST_ASSERT_EQUAL_CHAR(' ', question[first]);
  TEST_ASSERT_EQUAL_STRING("for QA signoff?", question + first + 1);
  TEST_ASSERT_TRUE(std::strlen(question + first + 1) <= 43);

  // The longest question the API takes fits two lines at any break.
  char longest[kMaxQuestionChars + 1];
  std::memset(longest, 'A', kMaxQuestionChars);
  longest[kMaxQuestionChars] = '\0';
  TEST_ASSERT_EQUAL_UINT(43, twoLineBreak(longest, 43));  // no space: mid-word
  TEST_ASSERT_TRUE(kMaxQuestionChars - 43 <= 43);

  // An early space is not used when it would leave too much for line two.
  const char *lopsided = "A BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB";  // 1 + 1 + 50
  TEST_ASSERT_EQUAL_UINT(43, twoLineBreak(lopsided, 43));
  // A space exactly at the limit is the break.
  TEST_ASSERT_EQUAL_UINT(4, twoLineBreak("AAAA BBB", 4));
}

void test_duration_format() {
  char out[16];
  formatDuration(0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0S", out);
  formatDuration(59, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("59S", out);
  formatDuration(120, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("2M", out);
  formatDuration(41 * 60 + 30, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("41M", out);
  formatDuration(72 * 60, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1H 12M", out);
  formatDuration(2 * 3600, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("2H", out);
  formatDuration(86400 * 3 + 4 * 3600, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("3D 4H", out);
  formatDuration(4294967295u, out, sizeof(out));
  TEST_ASSERT_TRUE(allInTinySet(out));
}

void test_text_buf_json_and_truncation() {
  char raw[64];
  TextBuf json(raw, sizeof(raw));
  json.add("{\"a\":");
  json.addJsonString("say \"hi\" \\ caf\xE9\t");
  json.addf(",\"n\":%d}", 7);
  TEST_ASSERT_EQUAL_STRING("{\"a\":\"say \\\"hi\\\" \\\\ caf\\u00E9\\u0009\",\"n\":7}", raw);
  TEST_ASSERT_FALSE(json.truncated());
  TEST_ASSERT_EQUAL_UINT(std::strlen(raw), json.length());

  Guarded small(8);
  TextBuf tight(small.data, 8);
  tight.add("0123456789");
  TEST_ASSERT_TRUE(tight.truncated());
  TEST_ASSERT_EQUAL_STRING("0123456", small.data);
  tight.addf("%d", 12345);
  tight.addJsonString("x");
  TEST_ASSERT_EQUAL_UINT(7, tight.length());
  TEST_ASSERT_TRUE(small.intact());

  Guarded mid(8);
  TextBuf partial(mid.data, 8);
  partial.add("abc");
  partial.addf("%s", "defghijkl");
  TEST_ASSERT_TRUE(partial.truncated());
  TEST_ASSERT_EQUAL_STRING("abcdefg", mid.data);
  TEST_ASSERT_TRUE(mid.intact());
}

// ---------------------------------------------------------------------------
// WordPacer
// ---------------------------------------------------------------------------

void test_words_split_on_whitespace() {
  const char *text = "  deploy\tfinished  in\n12 minutes ";
  TEST_ASSERT_EQUAL_UINT(5, countWords(text));
  char word[kWordBufferSize];
  TEST_ASSERT_TRUE(wordAt(text, 0, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING("deploy", word);
  TEST_ASSERT_TRUE(wordAt(text, 1, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING("finished", word);
  TEST_ASSERT_TRUE(wordAt(text, 4, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING("minutes", word);
  TEST_ASSERT_FALSE(wordAt(text, 5, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING("", word);
  TEST_ASSERT_EQUAL_UINT(0, countWords(""));
  TEST_ASSERT_EQUAL_UINT(0, countWords("   \n "));
  TEST_ASSERT_EQUAL_UINT(0, countWords(nullptr));
  TEST_ASSERT_FALSE(wordAt(nullptr, 0, word, sizeof(word)));
}

void test_card_layout_one_two_partial() {
  // 1. One line, the largest scale that fits: 14 characters fit at 7.
  CardLayout layout = cardLayout("build is green");
  TEST_ASSERT_TRUE(layout.whole);
  TEST_ASSERT_EQUAL_INT(7, layout.scale);
  TEST_ASSERT_EQUAL_UINT(14, layout.line1Len);
  TEST_ASSERT_EQUAL_UINT(0, layout.line2Len);
  TEST_ASSERT_EQUAL_INT(17, cardLayout("OK").scale);
  TEST_ASSERT_EQUAL_INT(17, cardLayout("5 NEW").scale);
  // 17 characters is the most one line holds (at 6).
  TEST_ASSERT_EQUAL_INT(6, cardLayout("ABCDEFGHIJKLMNOPQ").scale);
  TEST_ASSERT_EQUAL_UINT(0, cardLayout("ABCDEFGHIJKLMNOPQ").line2Len);

  // 2. Two lines at 8, 7, then 6, broken at a space.
  layout = cardLayout("deploy finished ok");  // 18: too long for one line
  TEST_ASSERT_TRUE(layout.whole);
  TEST_ASSERT_EQUAL_INT(8, layout.scale);
  TEST_ASSERT_EQUAL_UINT(6, layout.line1Len);   // "deploy"
  TEST_ASSERT_EQUAL_UINT(7, layout.line2Start);
  TEST_ASSERT_EQUAL_UINT(11, layout.line2Len);  // "finished ok"
  layout = cardLayout("first normal one here please");  // 28: only 17 + 17 holds it
  TEST_ASSERT_TRUE(layout.whole);
  TEST_ASSERT_EQUAL_INT(6, layout.scale);
  TEST_ASSERT_EQUAL_UINT(5, layout.wordsShown);
  TEST_ASSERT_TRUE(layout.line1Len <= 17 && layout.line2Len <= 17);
  TEST_ASSERT_TRUE(isStaticMessage("first normal one here please"));

  // 3. Too long for two lines: as many whole words as fit, at 6.
  const char *longText = "the nightly build finished without errors";
  layout = cardLayout(longText);
  TEST_ASSERT_FALSE(layout.whole);
  TEST_ASSERT_EQUAL_INT(6, layout.scale);
  TEST_ASSERT_EQUAL_UINT(17, layout.line1Len);  // "the nightly build"
  TEST_ASSERT_EQUAL_UINT(18, layout.line2Start);
  TEST_ASSERT_EQUAL_UINT(16, layout.line2Len);  // "finished without"
  TEST_ASSERT_EQUAL_UINT(5, layout.wordsShown);  // "errors" is the one more word
  TEST_ASSERT_FALSE(isStaticMessage(longText));

  // A word wider than a line is cut and counts as shown.
  layout = cardLayout("https://example.com/a/very/long/path is down");
  TEST_ASSERT_FALSE(layout.whole);
  TEST_ASSERT_EQUAL_UINT(17, layout.line1Len);
  TEST_ASSERT_TRUE(layout.wordsShown >= 2);
  // Empty is trivially whole.
  TEST_ASSERT_TRUE(cardLayout("").whole);
  TEST_ASSERT_TRUE(isStaticMessage(nullptr));
}

void test_words_long_tokens_are_ellipsized_at_twenty_four() {
  TEST_ASSERT_EQUAL_UINT(24, kMaxTokenChars);
  char word[kWordBufferSize];
  const char *exact = "abcdefghijklmnopqrstuvwx";  // 24: kept whole
  TEST_ASSERT_TRUE(wordAt(exact, 0, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING(exact, word);

  const char *url = "see https://example.com/a/very/long/path/that/never/ends now";
  TEST_ASSERT_TRUE(wordAt(url, 1, word, sizeof(word)));
  TEST_ASSERT_EQUAL_UINT(24, std::strlen(word));
  TEST_ASSERT_EQUAL_STRING("https://example.com/a...", word);
  TEST_ASSERT_TRUE(wordAt(url, 2, word, sizeof(word)));
  TEST_ASSERT_EQUAL_STRING("now", word);

  // A buffer too small for the word reports failure instead of cutting it.
  Guarded small(8);
  TEST_ASSERT_FALSE(wordAt(url, 1, small.data, 8));
  TEST_ASSERT_TRUE(small.intact());

  // A 500-character token is one ellipsized word.
  char huge[kMaxMessageChars + 1];
  std::memset(huge, 'z', kMaxMessageChars);
  huge[kMaxMessageChars] = '\0';
  TEST_ASSERT_EQUAL_UINT(1, countWords(huge));
  TEST_ASSERT_TRUE(wordAt(huge, 0, word, sizeof(word)));
  TEST_ASSERT_EQUAL_UINT(24, std::strlen(word));
}

void test_first_words() {
  char out[80];
  TEST_ASSERT_EQUAL_UINT(3, firstWords("  the build   is green now", 3, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("the build is", out);
  TEST_ASSERT_EQUAL_UINT(2, firstWords("only two", 3, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("only two", out);
  TEST_ASSERT_EQUAL_UINT(0, firstWords("", 3, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);

  Guarded small(10);
  TEST_ASSERT_EQUAL_UINT(2, firstWords("abc defg hijkl", 3, small.data, 10));
  TEST_ASSERT_EQUAL_STRING("abc defg", small.data);  // the third word did not fit whole
  TEST_ASSERT_TRUE(small.intact());

}

void test_pacer_timing() {
  WordPacer pacer;
  TEST_ASSERT_FALSE(pacer.active());
  TEST_ASSERT_TRUE(pacer.done(0));
  pacer.start(1000, 300, 5);  // 200 ms a word
  TEST_ASSERT_TRUE(pacer.active());
  TEST_ASSERT_EQUAL_UINT32(200, pacer.intervalMs());
  TEST_ASSERT_EQUAL_UINT(0, pacer.index(1000));
  TEST_ASSERT_EQUAL_UINT(0, pacer.index(1199));
  TEST_ASSERT_EQUAL_UINT(1, pacer.index(1200));
  TEST_ASSERT_EQUAL_UINT(4, pacer.index(1999));
  TEST_ASSERT_EQUAL_UINT(4, pacer.index(5000));  // clamped to the last word
  TEST_ASSERT_FALSE(pacer.done(1000 + 5 * 200 + kReplayTailMs - 1));
  TEST_ASSERT_TRUE(pacer.done(1000 + 5 * 200 + kReplayTailMs));
  // A stalled loop skips ahead instead of drifting.
  TEST_ASSERT_EQUAL_UINT(3, pacer.index(1000 + 700));

  pacer.start(0, 0, 3);  // a nonsense speed is clamped, not a division by zero
  TEST_ASSERT_EQUAL_UINT32(60000u / kReplayMinWpm, pacer.intervalMs());
  pacer.start(0, 60000, 3);
  TEST_ASSERT_EQUAL_UINT32(60000u / kReplayMaxWpm, pacer.intervalMs());
  pacer.start(0, 300, 0);
  TEST_ASSERT_FALSE(pacer.active());
  // millis() wrap-around.
  pacer.start(0xFFFFFF00u, 300, 4);
  TEST_ASSERT_EQUAL_UINT(2, pacer.index(0xFFFFFF00u + 450));
}

// ---------------------------------------------------------------------------
// AskState
// ---------------------------------------------------------------------------

void test_ask_pending_then_answered_by_tap() {
  AskState ask;
  TEST_ASSERT_TRUE(ask.status() == AskStatus::None);
  const uint16_t id = ask.begin("SHIP IT", "YES", "NO", 120, 1000);
  TEST_ASSERT_TRUE(id != 0);
  TEST_ASSERT_TRUE(ask.statusFor(id) == AskStatus::Pending);
  TEST_ASSERT_EQUAL_STRING("", ask.answer());
  TEST_ASSERT_EQUAL_STRING("pending", askStatusName(ask.statusFor(id)));
  TEST_ASSERT_TRUE(ask.statusFor(static_cast<uint16_t>(id + 1)) == AskStatus::None);
  TEST_ASSERT_TRUE(ask.statusFor(0) == AskStatus::None);
  TEST_ASSERT_EQUAL_UINT32(120, ask.remainingSeconds(1000));

  TEST_ASSERT_FALSE(ask.answer(2));
  TEST_ASSERT_TRUE(ask.answer(1));
  TEST_ASSERT_TRUE(ask.statusFor(id) == AskStatus::Answered);
  TEST_ASSERT_EQUAL_STRING("NO", ask.answer());
  TEST_ASSERT_EQUAL_INT(1, ask.chosen());
  TEST_ASSERT_FALSE(ask.answer(0));  // the first answer stands
  TEST_ASSERT_EQUAL_STRING("NO", ask.answer());
  TEST_ASSERT_FALSE(ask.tick(1000 + 500000));  // an answered question never expires
  TEST_ASSERT_TRUE(ask.status() == AskStatus::Answered);
}

void test_ask_second_ask_is_refused_while_pending() {
  AskState ask;
  const uint16_t first = ask.begin("ONE", "A", "B", 60, 0);
  TEST_ASSERT_EQUAL_UINT16(0, ask.begin("TWO", "C", "D", 60, 10));
  TEST_ASSERT_EQUAL_STRING("ONE", ask.question());
  TEST_ASSERT_TRUE(ask.answer(0));
  const uint16_t second = ask.begin("TWO", "C", "D", 60, 30);
  TEST_ASSERT_TRUE(second != 0 && second != first);
  TEST_ASSERT_TRUE(ask.statusFor(first) == AskStatus::None);  // replaced
  TEST_ASSERT_EQUAL_STRING("C", ask.option(0));
  TEST_ASSERT_EQUAL_STRING("", ask.answer());
}

void test_ask_expires() {
  AskState ask;
  const uint16_t id = ask.begin("Q", "A", "B", 30, 5000);
  TEST_ASSERT_FALSE(ask.tick(5000 + 29999));
  TEST_ASSERT_EQUAL_UINT32(1, ask.remainingSeconds(5000 + 29999));
  TEST_ASSERT_TRUE(ask.tick(5000 + 30000));
  TEST_ASSERT_FALSE(ask.tick(5000 + 30001));  // reported once
  TEST_ASSERT_TRUE(ask.statusFor(id) == AskStatus::Expired);
  TEST_ASSERT_EQUAL_STRING("", ask.answer());
  TEST_ASSERT_FALSE(ask.answer(0));
  TEST_ASSERT_TRUE(ask.begin("NEXT", "A", "B", 30, 40000) != 0);

  // Timeout clamps and the default.
  AskState clamp;
  clamp.begin("Q", "A", "B", 0, 0);
  TEST_ASSERT_EQUAL_UINT32(kAskDefaultTimeoutS, clamp.remainingSeconds(0));
  clamp.answer(0);
  clamp.begin("Q", "A", "B", 1, 0);
  TEST_ASSERT_EQUAL_UINT32(kAskMinTimeoutS, clamp.remainingSeconds(0));
  clamp.answer(0);
  clamp.begin("Q", "A", "B", 999999, 0);
  TEST_ASSERT_EQUAL_UINT32(kAskMaxTimeoutS, clamp.remainingSeconds(0));
}

void test_ask_tick_older_than_the_question_does_not_expire_it() {
  AskState ask;
  const uint16_t id = ask.begin("SHIP IT", "YES", "NO", 30, 5001);
  TEST_ASSERT_FALSE(ask.tick(5000));  // the loop's clock, read 1 ms before the request's
  TEST_ASSERT_TRUE(ask.statusFor(id) == AskStatus::Pending);
  TEST_ASSERT_EQUAL_UINT32(30, ask.remainingSeconds(5000));
  TEST_ASSERT_FALSE(ask.tick(5001 + 29999));
  TEST_ASSERT_TRUE(ask.tick(5001 + 30000));
}

void test_ask_tilt_answers_after_being_level() {
  AskState ask;
  ask.begin("SHIP IT", "YES", "NO", 120, 0);
  uint32_t t = 0;
  for (; t < 300; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.02f, t));  // level
  }
  // Tilt the right-hand end down (+): option B, but only after the hold time.
  const uint32_t tiltStart = t;
  bool answered = false;
  uint32_t answeredAt = 0;
  for (; t < tiltStart + 1000 && !answered; t += kSampleMs) {
    answered = ask.feedTilt(0.5f, t);
    answeredAt = t;
  }
  TEST_ASSERT_TRUE(answered);
  TEST_ASSERT_TRUE(answeredAt - tiltStart >= kTiltAnswerHoldMs);
  TEST_ASSERT_TRUE(answeredAt - tiltStart <= kTiltAnswerHoldMs + 2 * kSampleMs);
  TEST_ASSERT_EQUAL_STRING("NO", ask.answer());

  AskState left;
  left.begin("SHIP IT", "YES", "NO", 120, 0);
  left.feedTilt(0.0f, 0);
  answered = false;
  for (t = 8; t < 1000 && !answered; t += kSampleMs) {
    answered = left.feedTilt(-0.6f, t);
  }
  TEST_ASSERT_TRUE(answered);
  TEST_ASSERT_EQUAL_STRING("YES", left.answer());
}

void test_ask_tap_only_ignores_tilt() {
  AskState ask;
  ask.begin("RSVPNANO: BASH?", "ALLOW", "DENY", 30, 0, false);
  TEST_ASSERT_FALSE(ask.tiltAnswers());
  uint32_t t = 0;
  for (; t < 300; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.0f, t));  // level
  }
  // A held dip of the left end (ALLOW) answers nothing.
  for (; t < 5000; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(-0.8f, t));
  }
  TEST_ASSERT_TRUE(ask.pending());
  TEST_ASSERT_FALSE(ask.tiltArmed());
  TEST_ASSERT_TRUE(ask.answer(1));
  TEST_ASSERT_EQUAL_STRING("DENY", ask.answer());
  // The next question tilts again by default.
  ask.begin("Q", "A", "B", 30, t);
  TEST_ASSERT_TRUE(ask.tiltAnswers());
}

void test_ask_tilt_requires_prior_level() {
  AskState ask;
  ask.begin("Q", "A", "B", 120, 0);
  // The bar is already leaning when the question appears: nothing, however long.
  for (uint32_t t = 0; t < 5000; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.7f, t));
  }
  TEST_ASSERT_TRUE(ask.pending());
  // Passing through the dead band between level and tilted is not "level".
  for (uint32_t t = 5000; t < 6000; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.25f, t));
  }
  for (uint32_t t = 6000; t < 8000; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.7f, t));
  }
  TEST_ASSERT_TRUE(ask.pending());
}

void test_ask_tilt_needs_an_unbroken_hold() {
  AskState ask;
  ask.begin("Q", "A", "B", 120, 0);
  ask.feedTilt(0.0f, 0);
  uint32_t t = 8;
  // Repeated short tilts, each under the hold time, with a dip between.
  for (int burst = 0; burst < 6; ++burst) {
    for (uint32_t end = t + 300; t < end; t += kSampleMs) {
      TEST_ASSERT_FALSE(ask.feedTilt(0.6f, t));
    }
    for (uint32_t end = t + 40; t < end; t += kSampleMs) {
      TEST_ASSERT_FALSE(ask.feedTilt(0.3f, t));
    }
  }
  // Swinging from one side to the other restarts the hold as well.
  for (uint32_t end = t + 400; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.6f, t));
  }
  for (uint32_t end = t + 400; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(-0.6f, t));
  }
  TEST_ASSERT_TRUE(ask.pending());
  // Disarming (the bar was flipped) requires level again.
  ask.disarmTilt();
  for (uint32_t end = t + 2000; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(ask.feedTilt(0.6f, t));
  }
  TEST_ASSERT_FALSE(ask.feedTilt(NAN, t));
  TEST_ASSERT_TRUE(ask.pending());
}

// ---------------------------------------------------------------------------
// FlipDetector, RaiseDetector
// ---------------------------------------------------------------------------

void test_flip_never_fires_uncalibrated() {
  FlipDetector flip;
  TEST_ASSERT_FALSE(flip.calibrated());
  for (uint32_t t = 0; t < 5000; t += kSampleMs) {
    TEST_ASSERT_TRUE(flip.feed(-1.0f, t) == FlipDetector::Event::None);
    TEST_ASSERT_TRUE(flip.feed(1.0f, t) == FlipDetector::Event::None);
  }
  TEST_ASSERT_FALSE(flip.faceDown());
}

void test_flip_needs_the_hold_time() {
  FlipDetector flip;
  flip.configure(1);  // az is +1 g with the screen up
  uint32_t t = 0;
  for (; t < 500; t += kSampleMs) {
    TEST_ASSERT_TRUE(flip.feed(1.0f, t) == FlipDetector::Event::None);
  }
  // A 300 ms dip below the threshold (a toss, a bump) is not a flip.
  for (uint32_t end = t + 300; t < end; t += kSampleMs) {
    TEST_ASSERT_TRUE(flip.feed(-1.0f, t) == FlipDetector::Event::None);
  }
  TEST_ASSERT_TRUE(flip.feed(1.0f, t) == FlipDetector::Event::None);
  t += kSampleMs;
  TEST_ASSERT_FALSE(flip.faceDown());

  // Held face-down: fires once, at the hold time.
  const uint32_t start = t;
  int downEvents = 0;
  uint32_t firedAt = 0;
  for (; t < start + 2000; t += kSampleMs) {
    if (flip.feed(-0.95f, t) == FlipDetector::Event::FaceDown) {
      ++downEvents;
      firedAt = t;
    }
  }
  TEST_ASSERT_EQUAL_INT(1, downEvents);
  TEST_ASSERT_TRUE(firedAt - start >= kFlipHoldMs);
  TEST_ASSERT_TRUE(firedAt - start <= kFlipHoldMs + 2 * kSampleMs);
  TEST_ASSERT_TRUE(flip.faceDown());

  // On its edge (az near 0) counts as up again, after the same hold.
  int upEvents = 0;
  const uint32_t upStart = t;
  for (; t < upStart + 2000; t += kSampleMs) {
    upEvents += flip.feed(0.1f, t) == FlipDetector::Event::FaceUp ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(1, upEvents);
  TEST_ASSERT_FALSE(flip.faceDown());
}

void test_flip_respects_the_stored_sign() {
  FlipDetector flip;
  flip.configure(-1);  // this unit reads az = -1 g with the screen up
  for (uint32_t t = 0; t < 3000; t += kSampleMs) {
    TEST_ASSERT_TRUE(flip.feed(-1.0f, t) == FlipDetector::Event::None);  // screen up: nothing
  }
  bool down = false;
  for (uint32_t t = 3000; t < 4000; t += kSampleMs) {
    down = down || flip.feed(1.0f, t) == FlipDetector::Event::FaceDown;
  }
  TEST_ASSERT_TRUE(down);

  // Hysteresis: hovering between the exit and entry thresholds changes nothing.
  for (uint32_t t = 4000; t < 6000; t += kSampleMs) {
    TEST_ASSERT_TRUE(flip.feed(0.6f, t) == FlipDetector::Event::None);  // up = -0.6
  }
  TEST_ASSERT_TRUE(flip.faceDown());
}

void test_z_learn_5s_flat_still() {
  FlipDetector flip;
  TEST_ASSERT_EQUAL_UINT32(5000, kZLearnMs);
  flip.noteTap(-0.98f);  // tapped lying flat: this side is up
  // Flat and still for just under 5 s: nothing yet.
  uint32_t t = 0;
  for (; t < kZLearnMs; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, flip.learn(-0.98f, 0.01f, t));
  }
  // At 5 s: the sign of az, once.
  int8_t learned = 0;
  for (uint32_t end = t + 3 * kSampleMs; t < end && learned == 0; t += kSampleMs) {
    learned = flip.learn(-0.98f, 0.01f, t);
  }
  TEST_ASSERT_EQUAL_INT8(-1, learned);
  TEST_ASSERT_EQUAL_INT8(0, flip.learn(-0.98f, 0.01f, t));  // reported once

  // Moving (high-pass at kRaiseG / 2 or more) or not flat restarts the clock.
  FlipDetector moving;
  moving.noteTap(0.97f);
  t = 0;
  for (int round = 0; round < 4; ++round) {
    for (uint32_t end = t + 4000; t < end; t += kSampleMs) {
      TEST_ASSERT_EQUAL_INT8(0, moving.learn(0.97f, 0.02f, t));
    }
    TEST_ASSERT_EQUAL_INT8(0, moving.learn(0.97f, kRaiseG / 2.0f, t));  // a nudge
    t += kSampleMs;
    TEST_ASSERT_EQUAL_INT8(0, moving.learn(0.6f, 0.0f, t));  // propped at an angle
    t += kSampleMs;
  }
  learned = 0;
  for (uint32_t end = t + kZLearnMs + 100; t < end && learned == 0; t += kSampleMs) {
    learned = moving.learn(0.97f, 0.02f, t);
  }
  TEST_ASSERT_EQUAL_INT8(1, learned);
  // A sign that flips mid-stretch is a new stretch; NAN is not flat.
  FlipDetector flipping;
  flipping.noteTap(-0.97f);
  for (t = 0; t < 4000; t += kSampleMs) {
    flipping.learn(0.97f, 0.0f, t);
  }
  for (uint32_t end = t + 4000; t < end; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, flipping.learn(-0.97f, 0.0f, t));
  }
  TEST_ASSERT_EQUAL_INT8(0, flipping.learn(NAN, 0.0f, t));
  // Once calibrated it never learns again.
  FlipDetector done;
  done.configure(1);
  for (t = 0; t < 2 * kZLearnMs; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, done.learn(-0.98f, 0.0f, t));
  }
}

void test_z_learn_needs_a_tap_screen_up() {
  // Nobody touched it: lying face-down (or up) for a minute learns nothing.
  FlipDetector untouched;
  uint32_t t = 0;
  for (; t < 60000; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, untouched.learn(0.98f, 0.01f, t));
  }
  // A tap held at an angle says nothing about which side is up.
  untouched.noteTap(0.5f);
  for (uint32_t end = t + 2 * kZLearnMs; t < end; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, untouched.learn(0.98f, 0.01f, t));
  }

  // Tapped screen up, then turned over within 5 s: the face-down side is
  // never learned, however long it lies there.
  FlipDetector turned;
  turned.noteTap(-0.98f);
  for (t = 0; t < 60000; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, turned.learn(0.98f, 0.01f, t));
  }
  // Turned back screen up: that side matches the tap and is learned.
  int8_t learned = 0;
  for (uint32_t end = t + kZLearnMs + 100; t < end && learned == 0; t += kSampleMs) {
    learned = turned.learn(-0.98f, 0.01f, t);
  }
  TEST_ASSERT_EQUAL_INT8(-1, learned);

  // A tap in the middle of a stretch counts: the stretch needs no restart.
  FlipDetector late;
  for (t = 0; t < 8000; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, late.learn(0.97f, 0.01f, t));
  }
  late.noteTap(0.97f);
  TEST_ASSERT_EQUAL_INT8(1, late.learn(0.97f, 0.01f, t));
  // reset() (a new session) forgets the tap.
  FlipDetector fresh;
  fresh.noteTap(0.97f);
  fresh.reset();
  for (t = 0; t < 2 * kZLearnMs; t += kSampleMs) {
    TEST_ASSERT_EQUAL_INT8(0, fresh.learn(0.97f, 0.01f, t));
  }
}

void test_elapsed_reads_weeks_and_tolerates_small_future_stamps() {
  TEST_ASSERT_EQUAL_UINT32(0, elapsedMs(1000, 1000));
  TEST_ASSERT_EQUAL_UINT32(500, elapsedMs(1000, 500));
  TEST_ASSERT_EQUAL_UINT32(0, elapsedMs(1000, 1001));   // stamped a moment later: now
  TEST_ASSERT_EQUAL_UINT32(0, elapsedMs(1000, 61000));  // a minute "ahead": still now
  TEST_ASSERT_EQUAL_UINT32(0x200u, elapsedMs(0x100u, 0xFFFFFF00u));  // across the wrap
  // 25 and 40 days: real ages, not "just now".
  const uint32_t day = 86400000u;
  TEST_ASSERT_EQUAL_UINT32(25u * day, elapsedMs(25u * day + 7u, 7u));
  TEST_ASSERT_EQUAL_UINT32(40u * day, elapsedMs(40u * day + 7u, 7u));

  // A message after 25 quiet days chimes; the gap check does not see it as fresh.
  ChimeLimiter limiter;
  TEST_ASSERT_TRUE(limiter.onMessage(false, 1000).chime);
  const ChimeDecision later = limiter.onMessage(false, 1000 + 25u * day);
  TEST_ASSERT_TRUE(later.chime);
  TEST_ASSERT_FALSE(later.burst);
  TEST_ASSERT_TRUE(limiter.onMessage(true, 2000).chime);
  TEST_ASSERT_TRUE(limiter.onMessage(true, 2000 + 25u * day).chime);
}

void test_status_json_worst_case_fits() {
  // Every text field at its limit and every byte escaped as \u00XX (folded
  // Latin-1), five determinate lanes with huge numbers and an ETA, and the
  // longest answered question.
  char id[kMaxIdChars + 1];
  char label[kMaxLabelChars + 1];
  char note[kMaxNoteChars + 1];
  std::memset(id, '\xE9', kMaxIdChars);
  std::memset(label, '\xE9', kMaxLabelChars);
  std::memset(note, '\xE9', kMaxNoteChars);
  id[kMaxIdChars] = label[kMaxLabelChars] = note[kMaxNoteChars] = '\0';
  MeterBoard board;
  const uint32_t now = 0xF0000000u;
  for (size_t i = 0; i < kMaxMeters; ++i) {
    id[0] = static_cast<char>(0xC0 + i);  // distinct ids
    for (int step = 1; step <= 2; ++step) {
      MeterUpdate update;
      update.id = id;
      update.label = label;
      update.note = note;
      update.hasValue = true;
      update.value = 1.0e37f * static_cast<float>(step);
      update.hasMax = true;
      update.max = 3.0e38f;
      TEST_ASSERT_TRUE(board.update(update, now - 4000u + static_cast<uint32_t>(step) * 1000u).outcome !=
                       MeterOutcome::Invalid);
    }
  }
  TEST_ASSERT_EQUAL_UINT32(kMaxMeters, board.count());
  char question[kMaxQuestionChars + 1];
  char option[kMaxOptionChars + 1];
  std::memset(question, '\xE9', kMaxQuestionChars);
  std::memset(option, '\xE9', kMaxOptionChars);
  question[kMaxQuestionChars] = option[kMaxOptionChars] = '\0';
  AskState ask;
  TEST_ASSERT_TRUE(ask.begin(question, option, option, 120, now) != 0);
  TEST_ASSERT_TRUE(ask.answer(1));
  StatusHeader header;
  header.unread = 65535;
  header.waiting = 65535;
  header.view = "meters";
  header.dnd = header.faceDown = true;
  header.log = "write failed";

  static char buffer[kStatusReplyBytes];
  TextBuf json(buffer, sizeof(buffer));
  writeStatusJson(json, header, board, ask, now);
  TEST_ASSERT_FALSE(json.truncated());
  TEST_ASSERT_NOT_NULL(std::strstr(json.c_str(), "\"etaS\":"));
  TEST_ASSERT_NOT_NULL(std::strstr(json.c_str(), "\"max\":3e+38"));
  TEST_ASSERT_EQUAL_CHAR('}', json.c_str()[json.length() - 1]);
  // Headroom for a field limit raised a little later.
  TEST_ASSERT_TRUE(json.length() + 256 < sizeof(buffer));
}

void test_raise_fires_on_pick_up_not_on_a_knock() {
  RaiseDetector raise;
  uint32_t t = 0;
  for (; t < 2000; t += kSampleMs) {
    TEST_ASSERT_FALSE(raise.feed(0.0f, 0.0f, 1.0f, t));  // lying on the desk
  }
  // A 24 ms knock of 2 g: far above the threshold, far too short.
  for (uint32_t end = t + 24; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(raise.feed(0.0f, 0.0f, 3.0f, t));
  }
  for (uint32_t end = t + 2000; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(raise.feed(0.0f, 0.0f, 1.0f, t));
  }
  // Typing vibration: small, never over the threshold.
  for (uint32_t end = t + 2000; t < end; t += kSampleMs) {
    const float wobble = 0.05f * std::sin(static_cast<float>(t) * 0.2f);
    TEST_ASSERT_FALSE(raise.feed(wobble, 0.0f, 1.0f + wobble, t));
  }
  // A pick-up: the bar is lifted and turned toward the face over half a second.
  int fired = 0;
  const uint32_t liftStart = t;
  for (; t < liftStart + 600; t += kSampleMs) {
    const float progress = static_cast<float>(t - liftStart) / 600.0f;
    const float angle = progress * 1.2f;  // radians
    fired += raise.feed(0.0f, std::sin(angle) + 0.3f * std::sin(progress * 12.0f),
                        std::cos(angle) + 0.4f * std::sin(progress * 9.0f), t)
                 ? 1
                 : 0;
  }
  TEST_ASSERT_EQUAL_INT(1, fired);  // once, then the refractory period
}

void test_raise_ignores_a_gap_in_the_stream() {
  RaiseDetector raise;
  uint32_t t = 0;
  for (; t < 1000; t += kSampleMs) {
    raise.feed(0.0f, 0.0f, 1.0f, t);
  }
  // The bar was turned over during a long stall (an SD write): the new
  // orientation after the hole is not motion.
  t += 2000;
  for (uint32_t end = t + 1000; t < end; t += kSampleMs) {
    TEST_ASSERT_FALSE(raise.feed(1.0f, 0.0f, 0.0f, t));
  }
  TEST_ASSERT_FALSE(raise.feed(NAN, 0.0f, 1.0f, t));
}

// ---------------------------------------------------------------------------
// ChimeLimiter
// ---------------------------------------------------------------------------

void test_chime_once_per_ten_seconds() {
  ChimeLimiter limiter;
  TEST_ASSERT_EQUAL_UINT32(10000, kChimeMinGapMs);
  TEST_ASSERT_TRUE(limiter.onMessage(false, 1000).chime);
  TEST_ASSERT_FALSE(limiter.onMessage(false, 4000).chime);
  TEST_ASSERT_FALSE(limiter.onMessage(false, 10999).chime);
  TEST_ASSERT_TRUE(limiter.onMessage(false, 11000).chime);
  TEST_ASSERT_FALSE(limiter.onMessage(false, 20999).chime);
  TEST_ASSERT_TRUE(limiter.onMessage(false, 21000).chime);
  // Works from time zero and across millis() wrap-around.
  ChimeLimiter fresh;
  TEST_ASSERT_TRUE(fresh.onMessage(false, 0).chime);
  ChimeLimiter wrap;
  TEST_ASSERT_TRUE(wrap.onMessage(false, 0xFFFFF000u).chime);
  TEST_ASSERT_FALSE(wrap.onMessage(false, 0x00000100u).chime);
  TEST_ASSERT_TRUE(wrap.onMessage(false, 0xFFFFF000u + kChimeMinGapMs).chime);
}

void test_chime_burst_of_five_collapses() {
  ChimeLimiter limiter;
  int chimes = 0;
  bool burst[5] = {};
  for (int i = 0; i < 5; ++i) {
    const ChimeDecision decision = limiter.onMessage(false, 1000 + static_cast<uint32_t>(i) * 500);
    chimes += decision.chime ? 1 : 0;
    burst[i] = decision.burst;
  }
  TEST_ASSERT_EQUAL_INT(1, chimes);
  TEST_ASSERT_FALSE(burst[0]);
  TEST_ASSERT_FALSE(burst[1]);
  TEST_ASSERT_FALSE(burst[2]);
  TEST_ASSERT_TRUE(burst[3]);  // the fourth inside the window starts the burst
  TEST_ASSERT_TRUE(burst[4]);

  // Four spread over more than the window are separate messages.
  ChimeLimiter slow;
  for (int i = 0; i < 8; ++i) {
    TEST_ASSERT_FALSE(slow.onMessage(false, static_cast<uint32_t>(i) * 4000).burst);
  }
  // Exactly at the window edge still counts.
  ChimeLimiter edge;
  edge.onMessage(false, 0);
  edge.onMessage(false, 100);
  edge.onMessage(false, 200);
  TEST_ASSERT_TRUE(edge.onMessage(false, kBurstWindowMs).burst);
  ChimeLimiter past;
  past.onMessage(false, 0);
  past.onMessage(false, 100);
  past.onMessage(false, 200);
  TEST_ASSERT_FALSE(past.onMessage(false, kBurstWindowMs + 1).burst);
}

void test_chime_urgent_is_separate() {
  ChimeLimiter limiter;
  TEST_ASSERT_TRUE(limiter.onMessage(false, 0).chime);
  // An urgent message alerts even right after a normal chime...
  ChimeDecision decision = limiter.onMessage(true, 100);
  TEST_ASSERT_TRUE(decision.chime);
  TEST_ASSERT_FALSE(decision.burst);
  // ...but a loop of them cannot machine-gun the speaker,
  TEST_ASSERT_FALSE(limiter.onMessage(true, 200).chime);
  TEST_ASSERT_TRUE(limiter.onMessage(true, 100 + kUrgentChimeMinGapMs).chime);
  // and urgent messages never count toward a burst.
  ChimeLimiter mixed;
  mixed.onMessage(false, 0);
  mixed.onMessage(true, 10);
  mixed.onMessage(true, 20);
  mixed.onMessage(false, 30);
  TEST_ASSERT_FALSE(mixed.onMessage(false, 40).burst);
  TEST_ASSERT_TRUE(mixed.onMessage(false, 50).burst);
}

// ---------------------------------------------------------------------------
// ReconnectTimer, AccessKey
// ---------------------------------------------------------------------------

void test_reconnect_waits_then_retries_periodically() {
  ReconnectTimer timer;
  timer.reset(true, 0);
  TEST_ASSERT_TRUE(timer.step(true, 1000) == ReconnectTimer::Action::None);
  TEST_ASSERT_TRUE(timer.step(false, 5000) == ReconnectTimer::Action::None);  // link lost
  TEST_ASSERT_FALSE(timer.connected());
  TEST_ASSERT_TRUE(timer.step(false, 5000 + kReconnectAfterMs - 1) == ReconnectTimer::Action::None);
  TEST_ASSERT_TRUE(timer.step(false, 5000 + kReconnectAfterMs) == ReconnectTimer::Action::Retry);
  TEST_ASSERT_TRUE(timer.step(false, 5001 + kReconnectAfterMs) == ReconnectTimer::Action::None);
  TEST_ASSERT_TRUE(timer.step(false, 5000 + 2 * kReconnectAfterMs) == ReconnectTimer::Action::Retry);
  TEST_ASSERT_EQUAL_UINT32(2, timer.attempts());
  TEST_ASSERT_TRUE(timer.step(true, 5500 + 2 * kReconnectAfterMs) ==
                   ReconnectTimer::Action::Reconnected);
  TEST_ASSERT_TRUE(timer.step(true, 6000 + 2 * kReconnectAfterMs) == ReconnectTimer::Action::None);
  TEST_ASSERT_EQUAL_UINT32(1, timer.reconnects());
  // A blip shorter than the wait needs no retry.
  timer.step(false, 100000);
  TEST_ASSERT_TRUE(timer.step(true, 103000) == ReconnectTimer::Action::Reconnected);
  TEST_ASSERT_EQUAL_UINT32(2, timer.attempts());
}

void test_sample_watchdog_notices_a_silent_sensor_and_its_return() {
  SampleWatchdog dog;
  dog.reset(true, 1000);
  TEST_ASSERT_TRUE(dog.alive());
  uint32_t now = 1000;
  // A still bar: a sample every 100 ms, most loop passes without one.
  uint32_t lastSample = now;
  for (; now < 20000; now += 10) {
    const bool sample = now % 100 == 0;
    lastSample = sample ? now : lastSample;
    TEST_ASSERT_TRUE(dog.step(sample, now) == SampleWatchdog::Event::None);
  }
  // The reads start failing: reported once, kImuLostMs after the last sample.
  int lost = 0;
  for (; now < lastSample + kImuLostMs + 5000; now += 10) {
    if (dog.step(false, now) == SampleWatchdog::Event::Lost) {
      ++lost;
      TEST_ASSERT_TRUE(now - lastSample >= kImuLostMs);
      TEST_ASSERT_TRUE(now - lastSample < kImuLostMs + 20);
    }
  }
  TEST_ASSERT_EQUAL_INT(1, lost);
  TEST_ASSERT_FALSE(dog.alive());
  // It answers again: reported once.
  TEST_ASSERT_TRUE(dog.step(true, now) == SampleWatchdog::Event::Back);
  TEST_ASSERT_TRUE(dog.step(true, now + 10) == SampleWatchdog::Event::None);
  TEST_ASSERT_TRUE(dog.alive());

  // No sensor at entry: never "lost", and it may still turn up.
  SampleWatchdog absent;
  absent.reset(false, 0);
  TEST_ASSERT_TRUE(absent.step(false, kImuLostMs * 4) == SampleWatchdog::Event::None);
  TEST_ASSERT_FALSE(absent.alive());
}

void test_access_key_parsing_and_matching() {
  char key[kMaxKeyChars + 1];
  TEST_ASSERT_TRUE(parseConfLine("key=s3cret-Key_1.0", key, sizeof(key)) == ConfLine::Key);
  TEST_ASSERT_EQUAL_STRING("s3cret-Key_1.0", key);
  TEST_ASSERT_TRUE(parseConfLine("  key = abc123 \r\n", key, sizeof(key)) == ConfLine::Key);
  TEST_ASSERT_EQUAL_STRING("abc123", key);
  TEST_ASSERT_TRUE(parseConfLine("# key=commented", key, sizeof(key)) == ConfLine::Ignored);
  TEST_ASSERT_TRUE(parseConfLine("", key, sizeof(key)) == ConfLine::Ignored);
  TEST_ASSERT_TRUE(parseConfLine("volume=3", key, sizeof(key)) == ConfLine::Ignored);
  TEST_ASSERT_TRUE(parseConfLine("keyboard=us", key, sizeof(key)) == ConfLine::Ignored);
  // A key= line that cannot be used must be reported, never treated as "no key".
  TEST_ASSERT_TRUE(parseConfLine("key=", key, sizeof(key)) == ConfLine::BadKey);
  TEST_ASSERT_TRUE(parseConfLine("key=has space", key, sizeof(key)) == ConfLine::BadKey);
  TEST_ASSERT_TRUE(parseConfLine("key=<script>", key, sizeof(key)) == ConfLine::BadKey);
  TEST_ASSERT_TRUE(parseConfLine("key=a&b", key, sizeof(key)) == ConfLine::BadKey);
  char longLine[kMaxKeyChars + 10];
  std::memset(longLine, 'k', sizeof(longLine));
  std::memcpy(longLine, "key=", 4);
  longLine[sizeof(longLine) - 1] = '\0';
  TEST_ASSERT_TRUE(parseConfLine(longLine, key, sizeof(key)) == ConfLine::BadKey);
  TEST_ASSERT_EQUAL_STRING("", key);

  TEST_ASSERT_TRUE(keyMatches("abc123", "abc123"));
  TEST_ASSERT_FALSE(keyMatches("abc123", "abc124"));
  TEST_ASSERT_FALSE(keyMatches("abc123", "abc12"));
  TEST_ASSERT_FALSE(keyMatches("abc123", "abc1234"));
  TEST_ASSERT_FALSE(keyMatches("abc123", ""));
  TEST_ASSERT_FALSE(keyMatches("", ""));  // an empty key never authorises
  TEST_ASSERT_FALSE(keyMatches("abc123", nullptr));
}

// ---------------------------------------------------------------------------
// MeterBoard: the lane rules (five lanes, waiting and failed)
// ---------------------------------------------------------------------------

void test_five_lanes() {
  TEST_ASSERT_EQUAL_UINT(5, kMaxMeters);
  MeterBoard board;
  const char *ids[] = {"a", "b", "c", "d", "e", "f"};
  for (size_t i = 0; i < 5; ++i) {
    TEST_ASSERT_TRUE(board.update(stateUpdate(ids[i], LaneState::Running), 1000 + i).outcome ==
                     MeterOutcome::Created);
  }
  TEST_ASSERT_EQUAL_UINT(5, board.count());
  // On screen in creation order.
  for (size_t i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_STRING(ids[i], board.displayLane(i)->id);
  }
  TEST_ASSERT_NULL(board.displayLane(5));
  // A sixth evicts one: still five.
  board.update(stateUpdate("f", LaneState::Running), 2000);
  TEST_ASSERT_EQUAL_UINT(5, board.count());
  TEST_ASSERT_FALSE(hasLane(board, "a"));  // the least recently updated running lane
}

void test_eviction_spares_waiting() {
  MeterBoard board;
  board.update(stateUpdate("w1", LaneState::Waiting), 1000);  // oldest of all
  board.update(stateUpdate("w2", LaneState::Waiting), 2000);
  board.update(stateUpdate("f1", LaneState::Failed), 3000);
  board.update(stateUpdate("r1", LaneState::Running), 4000);
  board.update(stateUpdate("d1", LaneState::Done), 5000);  // newest, but done
  // Done goes first, however recent.
  board.update(stateUpdate("n1", LaneState::Running), 6000);
  TEST_ASSERT_FALSE(hasLane(board, "d1"));
  // Then the least recently updated Running lane (r1, not the newer n1).
  board.update(stateUpdate("n2", LaneState::Running), 7000);
  TEST_ASSERT_FALSE(hasLane(board, "r1"));
  TEST_ASSERT_TRUE(hasLane(board, "n1"));
  // Then the running lanes again, before any failed or waiting one.
  board.update(stateUpdate("n3", LaneState::Running), 8000);
  TEST_ASSERT_FALSE(hasLane(board, "n1"));
  // Make every remaining lane failed or waiting: the oldest Failed goes first.
  board.update(stateUpdate("n2", LaneState::Failed), 9000);
  board.update(stateUpdate("n3", LaneState::Waiting), 10000);
  board.update(stateUpdate("x1", LaneState::Running), 11000);
  TEST_ASSERT_FALSE(hasLane(board, "f1"));
  TEST_ASSERT_TRUE(hasLane(board, "n2"));
  board.update(stateUpdate("x1", LaneState::Failed), 12000);
  board.update(stateUpdate("x2", LaneState::Running), 13000);
  TEST_ASSERT_FALSE(hasLane(board, "n2"));
  board.update(stateUpdate("x2", LaneState::Failed), 14000);
  board.update(stateUpdate("x3", LaneState::Running), 15000);
  TEST_ASSERT_FALSE(hasLane(board, "x1"));
  // Only waiting lanes and failed x2 / running x3 left: the waiting ones last.
  TEST_ASSERT_TRUE(hasLane(board, "w1") && hasLane(board, "w2") && hasLane(board, "n3"));
  board.update(stateUpdate("x3", LaneState::Waiting), 16000);
  board.update(stateUpdate("x2", LaneState::Waiting), 17000);
  board.update(stateUpdate("y1", LaneState::Running), 18000);  // all five waiting now
  TEST_ASSERT_FALSE(hasLane(board, "w1"));  // the oldest waiting lane
  TEST_ASSERT_TRUE(hasLane(board, "w2"));
}

void test_waiting_exempt_from_stale_stall() {
  MeterBoard board;
  board.update(stateUpdate("agent", LaneState::Running), 0);
  board.update(stateUpdate("agent", LaneState::Waiting), 1000);
  int stalls = 0;
  for (uint32_t now = 1000; now < kWaitingAbandonMs; now += 5000) {
    const MeterTick tick = board.tick(now);
    stalls += tick.stalledLane >= 0 ? 1 : 0;
    TEST_ASSERT_FALSE(tick.changed);
    TEST_ASSERT_FALSE(MeterBoard::isStale(*board.displayLane(0), now));
  }
  TEST_ASSERT_EQUAL_INT(0, stalls);
  TEST_ASSERT_EQUAL_UINT(1, board.count());
  // A tap clears finished and stale lanes, never a waiting one.
  TEST_ASSERT_FALSE(board.clearInactive(kWaitingAbandonMs - 1));
  // Abandoned after four hours of silence.
  TEST_ASSERT_EQUAL_UINT32(4u * 3600000u, kWaitingAbandonMs);
  TEST_ASSERT_TRUE(board.tick(1000 + kWaitingAbandonMs).changed);
  TEST_ASSERT_EQUAL_UINT(0, board.count());
  // A Running lane still goes stale as before.
  board.update(stateUpdate("job", LaneState::Running), 0);
  TEST_ASSERT_TRUE(MeterBoard::isStale(*board.displayLane(0), kMeterStaleMs));
}

void test_failed_lane_sticks_until_tap() {
  MeterBoard board;
  board.update(stateUpdate("build", LaneState::Running), 0);
  board.update(stateUpdate("build", LaneState::Failed), 1000);
  board.update(stateUpdate("lint", LaneState::Done), 1000);
  board.tick(1000 + kMeterFinishedLingerMs);  // done lanes linger 10 minutes...
  TEST_ASSERT_FALSE(hasLane(board, "lint"));
  for (uint32_t now = 1000; now < 1000 + 2 * kMeterAbandonMs; now += 10000) {
    TEST_ASSERT_EQUAL_INT(-1, board.tick(now).stalledLane);
  }
  TEST_ASSERT_TRUE(hasLane(board, "build"));  // ...failed ones stay
  // The tap on the meter screen clears it.
  Rig rig;
  rig.meter(stateUpdate("build", LaneState::Running));
  rig.now += 2000;
  rig.meter(stateUpdate("build", LaneState::Failed));
  TEST_ASSERT_EQUAL_INT(1, rig.errors);
  rig.run(kMeterAbandonMs + 60000, 1000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);
  rig.tap();
  TEST_ASSERT_EQUAL_UINT(0, rig.meters.count());
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);  // the tap is acknowledged
  // A tap with nothing to clear still ticks.
  rig.meter(stateUpdate("train", LaneState::Running));
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);
  rig.tap();
  TEST_ASSERT_EQUAL_UINT(1, rig.meters.count());
  TEST_ASSERT_EQUAL_INT(2, rig.ticks);
}

// ---------------------------------------------------------------------------
// Presenter: the whole behaviour, on a hand-moved clock
// ---------------------------------------------------------------------------

void test_presenter_starts_idle_and_dims() {
  Rig rig;
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kIdleDimAfterMs - 100);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(200);
  TEST_ASSERT_TRUE(rig.presenter.dimmed(rig.now));
  // A touch that is not a tap, a pick-up and a message all restore it.
  rig.presenter.noteActivity(rig.now);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kIdleDimAfterMs + 100);
  rig.presenter.onRaise(rig.now);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kIdleDimAfterMs + 100);
  rig.say("hi");
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
}

void test_dim_any_view() {
  Rig rig;
  // A normal card dims like everything else.
  rig.say("build is green");
  rig.run(kIdleDimAfterMs + 100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_TRUE(rig.presenter.dimmed(rig.now));
  rig.tap();
  // Meters dim; plain progress is not activity...
  rig.meter(valueUpdate("train", 1, 50));
  rig.run(kIdleDimAfterMs - 1000);
  rig.meter(valueUpdate("train", 2, 50));
  rig.run(1100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);
  TEST_ASSERT_TRUE(rig.presenter.dimmed(rig.now));
  // ...but a lane that needs you, finishes or fails is.
  rig.meter(stateUpdate("train", LaneState::Waiting));
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kIdleDimAfterMs + 100);
  rig.meter(stateUpdate("train", LaneState::Done));
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kIdleDimAfterMs + 100);
  // A quiet message raises the unread count: that counts too.
  rig.say("fyi", Priority::Quiet);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  // Ask and Replay never dim.
  rig.presenter.startAsk("SHIP IT", "YES", "NO", 120, rig.now);
  rig.run(kIdleDimAfterMs * 2);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.tap(100);
  rig.run(kAskFlashMs + 100);
  rig.run(kChimeMinGapMs);
  rig.say("the nightly build finished without errors");
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now + kIdleDimAfterMs * 2));
  // An urgent card stays lit while it pulses, then may dim.
  rig.run(5000);
  rig.say("disk full", Priority::Urgent);
  rig.run(kIdleDimAfterMs * 2, 200);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgentPulsing(rig.now));
  TEST_ASSERT_FALSE(rig.presenter.dimmed(rig.now));
  rig.run(kUrgentMaxMs, 500);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_FALSE(rig.presenter.cardUrgentPulsing(rig.now));
  TEST_ASSERT_TRUE(rig.presenter.dimmed(rig.now));
}

void test_presenter_short_message_is_a_static_card() {
  Rig rig;
  const uint16_t id = rig.say("build is green", Priority::Normal, "CI");
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(id, rig.presenter.card()->id);
  TEST_ASSERT_FALSE(rig.presenter.cardUrgent());
  // It waits: no auto-advance, and a pick-up changes nothing for a short one.
  rig.run(30000);
  rig.presenter.onRaise(rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());
  rig.tap();
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.count());  // still in the history
}

void test_card_folds_after_45s() {
  Rig rig;
  TEST_ASSERT_EQUAL_UINT32(45000, kCardFoldMs);
  const uint16_t id = rig.say("build is green");
  rig.run(kCardFoldMs - 1000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  // A touch (or a pick-up) starts the 45 s over.
  rig.presenter.noteActivity(rig.now);
  rig.run(kCardFoldMs - 1000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  rig.presenter.onRaise(rig.now);
  rig.run(kCardFoldMs - 1000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  rig.run(2000);
  // Folded: off the screen, still unread, not waiting for another turn.
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_TRUE(rig.queue.find(id)->unread);
  TEST_ASSERT_FALSE(rig.queue.find(id)->pending);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());
  // The lanes underneath come back: a card does not sit on them for hours.
  rig.meter(stateUpdate("train", LaneState::Running));
  rig.run(kChimeMinGapMs);
  rig.say("tests are green");
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  rig.run(kCardFoldMs + 100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);
  // A reopened (read) card folds the same way.
  rig.presenter.replayFromHistory(id, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  rig.run(kCardFoldMs + 100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);
}

void test_urgent_never_folds_stops_pulsing() {
  Rig rig;
  rig.say("disk full", Priority::Urgent);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgentPulsing(rig.now));
  rig.run(kUrgentMaxMs - 1000, 200);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgentPulsing(rig.now));
  rig.run(2000, 200);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_FALSE(rig.presenter.cardUrgentPulsing(rig.now));  // steady now
  const int urgents = rig.urgents;
  rig.run(kCardFoldMs * 20, 500);  // fifteen minutes, nobody taps
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_EQUAL_INT(urgents, rig.urgents);  // and silent
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
}

void test_presenter_long_message_waits_then_replays_on_tap() {
  Rig rig;
  rig.say("the nightly build finished without errors");  // 6 words, too long for its card
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  // Raise-to-read: nothing is flashed until someone notices.
  rig.run(30000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());

  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  TEST_ASSERT_EQUAL_UINT(6, rig.presenter.replayWordCount());
  TEST_ASSERT_EQUAL_UINT(0, rig.presenter.replayIndex(rig.now));  // from word one
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());
  const uint32_t start = rig.now;
  size_t lastIndex = 0;
  uint32_t lastRevision = rig.presenter.revision();
  int wordChanges = 0;
  while (rig.presenter.view() == View::Replay) {
    rig.run(20);
    const size_t index = rig.presenter.replayIndex(rig.now);
    TEST_ASSERT_TRUE(index >= lastIndex);  // never backwards
    if (index != lastIndex) {
      TEST_ASSERT_TRUE(rig.presenter.revision() != lastRevision);  // each word is redrawn
      ++wordChanges;
      lastIndex = index;
      lastRevision = rig.presenter.revision();
    }
    TEST_ASSERT_TRUE(rig.now - start < 10000);
  }
  TEST_ASSERT_EQUAL_INT(5, wordChanges);
  // 300 wpm: 6 words at 200 ms plus the tail.
  TEST_ASSERT_UINT32_WITHIN(60, 6 * 200 + kReplayTailMs, rig.now - start);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_NULL(rig.presenter.card());
}

void test_presenter_pick_up_starts_the_replay() {
  Rig rig;
  rig.say("the nightly build finished without errors");
  rig.presenter.onRaise(rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  // A tap during the replay stops it, with a tick.
  rig.run(300);
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());
  // BOOT does the same.
  rig.run(kChimeMinGapMs);
  rig.say("the nightly build finished without errors again");
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  TEST_ASSERT_TRUE(rig.presenter.cancelReplay(rig.now));
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_FALSE(rig.presenter.cancelReplay(rig.now));
}

void test_presenter_quiet_is_history_only() {
  Rig rig;
  rig.say("fyi backup ran", Priority::Quiet);
  TEST_ASSERT_EQUAL_INT(0, rig.chimes + rig.urgents);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());
  rig.run(5000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  rig.presenter.historyOpened();
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());
}

void test_presenter_urgent_pulses_rebeeps_and_clears_on_tap() {
  Rig rig;
  rig.say("first normal one here please");  // an unread normal card
  const uint16_t urgent = rig.say("disk full", Priority::Urgent);
  TEST_ASSERT_EQUAL_INT(1, rig.urgents);  // three rising notes, at once
  // The urgent card takes the screen; the normal one goes back in the queue.
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(urgent, rig.presenter.card()->id);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.pendingCount());

  // A pick-up does not clear a short urgent card.
  rig.presenter.onRaise(rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());

  // Re-beeps once a minute, for five minutes at most.
  rig.run(kUrgentRebeepMs - 1000);
  TEST_ASSERT_EQUAL_INT(1, rig.urgents);
  rig.run(2000);
  TEST_ASSERT_EQUAL_INT(2, rig.urgents);
  rig.run(kUrgentMaxMs * 2, 200);
  TEST_ASSERT_EQUAL_INT(1 + static_cast<int>(kUrgentMaxMs / kUrgentRebeepMs) - 1, rig.urgents);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());  // still up, steady and silent

  rig.tap();
  TEST_ASSERT_FALSE(rig.presenter.cardUrgent());
  // The displaced normal message gets its card back.
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_TRUE(rig.presenter.card()->priority == Priority::Normal);
  const int urgentsAfterTap = rig.urgents;
  rig.run(kUrgentRebeepMs * 3, 200);
  TEST_ASSERT_EQUAL_INT(urgentsAfterTap, rig.urgents);
}

void test_burst_leaves_no_card() {
  Rig rig;
  for (int i = 0; i < 5; ++i) {
    char text[32];
    std::snprintf(text, sizeof(text), "job %d finished ok today", i);
    rig.say(text);
    rig.run(400);
  }
  // One chime; the fourth arrival folded the card and everything waiting.
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_NULL(rig.presenter.card());
  TEST_ASSERT_EQUAL_UINT(5, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.pendingCount());
  // More keep counting, silently and without a card.
  rig.say("job 5 finished ok today");
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(6, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);

  // An urgent one still gets its own card, and the idle hero is underneath.
  rig.say("fire", Priority::Urgent);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(6, rig.queue.unreadCount());
  // Opening the list reads them all.
  rig.presenter.historyOpened();
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());
  // The next lone message is an ordinary card again.
  rig.run(kBurstWindowMs + 1000);
  rig.say("back to normal");
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
}

void test_presenter_face_down_queues_then_flushes_urgent_first() {
  Rig rig;
  rig.presenter.setFaceDown(true, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  TEST_ASSERT_TRUE(rig.presenter.dnd());
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);  // "heard you": the one sound DND makes

  const uint16_t first = rig.say("first normal message here now");
  rig.run(15000);
  const uint16_t urgent = rig.say("server room is on fire", Priority::Urgent);
  rig.run(15000);
  const uint16_t second = rig.say("second normal");
  rig.say("quiet note", Priority::Quiet);
  rig.run(kUrgentRebeepMs * 2, 200);
  // Silence, darkness, everything held back; touch is ignored.
  TEST_ASSERT_EQUAL_INT(0, rig.chimes + rig.urgents);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  rig.presenter.onRaise(rig.now);
  TEST_ASSERT_EQUAL_UINT(3, rig.queue.pendingCount());
  TEST_ASSERT_EQUAL_UINT(4, rig.queue.unreadCount());

  // Face-up: one chime, the urgent card first, the normal ones folded.
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(urgent, rig.presenter.card()->id);
  TEST_ASSERT_EQUAL_INT(1, rig.urgents);  // its alert, now that it may sound
  TEST_ASSERT_FALSE(rig.queue.find(first)->pending);
  TEST_ASSERT_FALSE(rig.queue.find(second)->pending);
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  // first, second and the quiet one wait in "N NEW".
  TEST_ASSERT_EQUAL_UINT(3, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.pendingCount());
}

void test_presenter_face_down_takes_back_the_card_on_screen() {
  Rig rig;
  const uint16_t id = rig.say("the nightly build finished without errors");
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  rig.presenter.setFaceDown(true, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.pendingCount());  // not lost, not read
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);  // folded into "1 NEW"
  TEST_ASSERT_TRUE(rig.queue.find(id)->unread);
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);  // its arrival, then "something waited"

  // Nothing waiting: face-up gives a tick and no chime.
  rig.presenter.historyOpened();
  rig.run(3000);
  rig.presenter.setFaceDown(true, rig.now);
  rig.tick();
  const int ticks = rig.ticks;
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(ticks + 1, rig.ticks);
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
}

void test_presenter_many_messages_during_dnd_collapse() {
  Rig rig;
  rig.presenter.setFaceDown(true, rig.now);
  for (int i = 0; i < 6; ++i) {
    rig.say("one of many messages waiting");
    rig.run(60000, 500);
  }
  rig.say("and one urgent", Priority::Urgent);
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);  // the urgent one first
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);  // not six cards to tap through
  TEST_ASSERT_EQUAL_UINT(6, rig.queue.unreadCount());
}

void test_presenter_manual_dnd_is_silent_with_the_screen_on() {
  Rig rig;
  rig.presenter.setManualDnd(true, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
  rig.say("held back while busy", Priority::Urgent);
  rig.run(kUrgentRebeepMs * 2, 200);
  TEST_ASSERT_EQUAL_INT(0, rig.chimes + rig.urgents);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.pendingCount());
  // Flipping the bar while the menu toggle is on changes nothing audible.
  rig.presenter.setFaceDown(true, rig.now);
  rig.tick();
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);

  rig.presenter.setManualDnd(false, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_EQUAL_INT(1, rig.urgents);
}

void test_presenter_meters_done_failed_and_stall_message() {
  Rig rig;
  MeterUpdate update = valueUpdate("train", 0, 50);
  update.label = "TRAIN";
  TEST_ASSERT_TRUE(rig.meter(update).outcome == MeterOutcome::Created);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);

  // No update for 15 minutes: exactly one quiet "TRAIN STALLED" message.
  rig.run(kStallAlertMs + 60000, 500);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.count());
  TEST_ASSERT_EQUAL_STRING("TRAIN STALLED", rig.queue.newest(0)->text);
  TEST_ASSERT_TRUE(rig.queue.newest(0)->priority == Priority::Quiet);
  TEST_ASSERT_EQUAL_INT(0, rig.chimes);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);  // no card over the lanes
  rig.run(kStallAlertMs, 500);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.count());

  // An invalid update changes and plays nothing.
  MeterUpdate bad;
  bad.id = "x";
  TEST_ASSERT_TRUE(rig.meter(bad).outcome == MeterOutcome::Invalid);
  TEST_ASSERT_EQUAL_UINT(1, rig.meters.count());

  // A tap clears stale lanes; with none left the idle screen returns.
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
}

void test_lane_done_posts_quiet_history() {
  Rig rig;
  MeterUpdate update = stateUpdate("train", LaneState::Running);
  update.label = "TRAIN";
  rig.meter(update);
  for (int minute = 0; minute < 72; minute += 6) {  // heartbeats: no STALLED line
    rig.run(6u * 60000u, 1000);
    rig.meter(stateUpdate("train", LaneState::Running));
  }
  rig.meter(stateUpdate("train", LaneState::Done));
  TEST_ASSERT_EQUAL_INT(1, rig.successes);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.count());
  const Message *done = rig.queue.newest(0);
  TEST_ASSERT_EQUAL_STRING("TRAIN DONE IN 1H 12M", done->text);
  TEST_ASSERT_EQUAL_STRING("METER", done->title);
  TEST_ASSERT_TRUE(done->priority == Priority::Quiet);
  TEST_ASSERT_TRUE(done->unread);            // counted in "N NEW"
  TEST_ASSERT_FALSE(done->pending);          // but no card
  TEST_ASSERT_FALSE(done->logged);           // and it goes to the SD log
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Meters);

  // Failed: the lane's note, or how long it ran.
  rig.meter(stateUpdate("lint", LaneState::Running));
  rig.run(3u * 60000u, 1000);
  rig.meter(stateUpdate("lint", LaneState::Failed));
  TEST_ASSERT_EQUAL_INT(1, rig.errors);
  TEST_ASSERT_EQUAL_STRING("lint FAILED - AFTER 3M", rig.queue.newest(0)->text);
  MeterUpdate withNote = stateUpdate("deploy", LaneState::Failed);
  withNote.note = "EXIT 2 AFTER 5S";
  rig.meter(withNote);
  TEST_ASSERT_EQUAL_STRING("deploy FAILED - EXIT 2 AFTER 5S", rig.queue.newest(0)->text);
  TEST_ASSERT_EQUAL_UINT(3, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_INT(0, rig.chimes);
  // Repeating the final update does not post it again.
  rig.meter(stateUpdate("train", LaneState::Done));
  TEST_ASSERT_EQUAL_UINT(3, rig.queue.count());
}

void test_waiting_chime_needs_60s_run() {
  TEST_ASSERT_EQUAL_UINT32(60000, kWaitChimeMinRunMs);
  Rig rig;
  // An agent that hands the turn back within a minute: no sound.
  rig.meter(stateUpdate("agent", LaneState::Running));
  rig.run(30000);
  MeterResult result = rig.meter(stateUpdate("agent", LaneState::Waiting));
  TEST_ASSERT_TRUE(result.enteredWaiting);
  TEST_ASSERT_UINT32_WITHIN(100, 30000, result.ranMs);
  TEST_ASSERT_EQUAL_INT(0, rig.chimes);
  // Still waiting: a repeat is not a new entry.
  result = rig.meter(stateUpdate("agent", LaneState::Waiting));
  TEST_ASSERT_FALSE(result.enteredWaiting);
  // After a real run: one chime.
  rig.meter(stateUpdate("agent", LaneState::Running));
  rig.run(kWaitChimeMinRunMs + 1000, 500);
  result = rig.meter(stateUpdate("agent", LaneState::Waiting));
  TEST_ASSERT_TRUE(result.enteredWaiting);
  TEST_ASSERT_TRUE(result.ranMs >= kWaitChimeMinRunMs);
  TEST_ASSERT_EQUAL_INT(1, rig.chimes);
  // Heartbeats while running do not restart the run clock.
  rig.meter(stateUpdate("agent", LaneState::Running));
  for (int i = 0; i < 4; ++i) {
    rig.run(20000, 500);
    rig.meter(stateUpdate("agent", LaneState::Running));
  }
  TEST_ASSERT_TRUE(rig.meter(stateUpdate("agent", LaneState::Waiting)).ranMs >= 80000);
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);
  // The chime shares the limiter's gap, and DND keeps it silent.
  rig.meter(stateUpdate("other", LaneState::Running));
  rig.run(kWaitChimeMinRunMs + 1000, 500);
  rig.presenter.setManualDnd(true, rig.now);
  rig.meter(stateUpdate("other", LaneState::Waiting));
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);
  // A lane created already waiting has not run: no chime.
  rig.presenter.setManualDnd(false, rig.now);
  rig.run(kChimeMinGapMs);
  const int before = rig.chimes;
  TEST_ASSERT_EQUAL_UINT32(0, rig.meter(stateUpdate("fresh", LaneState::Waiting)).ranMs);
  TEST_ASSERT_EQUAL_INT(before, rig.chimes);
}

void test_presenter_ask_tap_tilt_and_expiry() {
  Rig rig;
  rig.say("a card that was already up");
  const uint16_t id = rig.presenter.startAsk("SHIP IT", "YES", "NO", 120, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(id != 0);
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);  // the card, then the question
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);  // a blocked script comes first
  TEST_ASSERT_EQUAL_UINT16(0, rig.presenter.startAsk("AGAIN", "A", "B", 120, rig.now));

  rig.tap(100);  // left half
  TEST_ASSERT_TRUE(rig.ask.statusFor(id) == AskStatus::Answered);
  TEST_ASSERT_EQUAL_STRING("YES", rig.ask.answer());
  TEST_ASSERT_EQUAL_INT(1, rig.confirms);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);  // the chosen half blinks
  TEST_ASSERT_EQUAL_INT(0, rig.presenter.askFlashSide());
  rig.run(kAskFlashMs + 100);
  TEST_ASSERT_EQUAL_INT(-1, rig.presenter.askFlashSide());
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);  // what was underneath

  // x = 320 is the right half.
  const uint16_t second = rig.presenter.startAsk("AGAIN", "A", "B", 120, rig.now);
  rig.tap(kAskSplitX);
  TEST_ASSERT_EQUAL_STRING("B", rig.ask.answer());
  rig.run(kAskFlashMs + 100);

  // Tilt: level first, then held.
  const uint16_t third = rig.presenter.startAsk("TILT", "LEFT", "RIGHT", 120, rig.now);
  TEST_ASSERT_TRUE(third != 0 && third != second);
  for (int i = 0; i < 20; ++i) {
    rig.now += kSampleMs;
    rig.presenter.onTilt(0.0f, rig.now);
  }
  for (int i = 0; i < 100 && rig.ask.pending(); ++i) {
    rig.now += kSampleMs;
    rig.presenter.onTilt(-0.5f, rig.now);
  }
  rig.tick();
  TEST_ASSERT_EQUAL_STRING("LEFT", rig.ask.answer());
  TEST_ASSERT_EQUAL_INT(3, rig.confirms);
  rig.run(kAskFlashMs + 100);

  // Expiry: see test_ask_expired_hold.
  const uint16_t fourth = rig.presenter.startAsk("SLOW", "A", "B", 10, rig.now);
  rig.run(9000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  rig.run(1100);
  TEST_ASSERT_TRUE(rig.ask.statusFor(fourth) == AskStatus::Expired);
  rig.run(kAskExpiredMs + 100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
}

void test_ask_expired_hold() {
  Rig rig;
  const uint16_t id = rig.presenter.startAsk("SLOW", "A", "B", 10, rig.now);
  rig.run(10000);
  TEST_ASSERT_TRUE(rig.ask.statusFor(id) == AskStatus::Expired);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  TEST_ASSERT_TRUE(rig.presenter.expiredShowing());
  TEST_ASSERT_EQUAL_INT(1, rig.dones);
  // A tap in the window does nothing: no answer, no sound.
  rig.tap(100);
  TEST_ASSERT_TRUE(rig.ask.statusFor(id) == AskStatus::Expired);
  TEST_ASSERT_EQUAL_INT(0, rig.confirms);
  TEST_ASSERT_EQUAL_INT(0, rig.ticks);
  rig.run(kAskExpiredMs - 200);
  TEST_ASSERT_TRUE(rig.presenter.expiredShowing());
  rig.run(300);
  TEST_ASSERT_FALSE(rig.presenter.expiredShowing());
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  // A new question replaces the hold at once.
  rig.presenter.startAsk("SLOW", "A", "B", 5, rig.now);
  rig.run(5100);
  TEST_ASSERT_TRUE(rig.presenter.expiredShowing());
  const uint16_t next = rig.presenter.startAsk("NEXT", "A", "B", 60, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(next != 0);
  TEST_ASSERT_FALSE(rig.presenter.expiredShowing());
  rig.tap(600);
  TEST_ASSERT_EQUAL_STRING("B", rig.ask.answer());
}

void test_tilt_progress() {
  AskState ask;
  ask.begin("Q", "A", "B", 120, 0);
  TEST_ASSERT_FALSE(ask.tiltArmed());
  TEST_ASSERT_EQUAL_INT(-1, ask.tiltSide());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, ask.tiltProgress(0));
  ask.feedTilt(0.0f, 0);
  TEST_ASSERT_TRUE(ask.tiltArmed());
  ask.feedTilt(0.6f, 100);  // the hold starts
  TEST_ASSERT_EQUAL_INT(1, ask.tiltSide());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, ask.tiltProgress(100));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, ask.tiltProgress(100 + kTiltAnswerHoldMs / 2));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, ask.tiltProgress(100 + kTiltAnswerHoldMs * 3));
  ask.feedTilt(0.25f, 200);  // the dead band: the hold is gone
  TEST_ASSERT_EQUAL_INT(-1, ask.tiltSide());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, ask.tiltProgress(300));
  ask.feedTilt(-0.6f, 300);
  TEST_ASSERT_EQUAL_INT(0, ask.tiltSide());

  // The Presenter ticks when a hold starts and confirms the answer.
  Rig rig;
  rig.presenter.startAsk("TILT", "LEFT", "RIGHT", 120, rig.now);
  rig.tick();
  rig.presenter.onTilt(0.0f, rig.now);
  TEST_ASSERT_EQUAL_INT(0, rig.ticks);
  for (int i = 0; i < 10; ++i) {
    rig.now += kSampleMs;
    rig.presenter.onTilt(0.6f, rig.now);
  }
  rig.tick();
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
  TEST_ASSERT_TRUE(rig.ask.tiltProgress(rig.now) > 0.0f);
  for (int i = 0; i < 100 && rig.ask.pending(); ++i) {
    rig.now += kSampleMs;
    rig.presenter.onTilt(0.6f, rig.now);
  }
  rig.tick();
  TEST_ASSERT_EQUAL_STRING("RIGHT", rig.ask.answer());
  TEST_ASSERT_EQUAL_INT(1, rig.confirms);
  TEST_ASSERT_EQUAL_INT(1, rig.ticks);
}

void test_presenter_ask_while_face_down_ignores_tilt_and_touch() {
  Rig rig;
  rig.presenter.setFaceDown(true, rig.now);
  const uint16_t id = rig.presenter.startAsk("SHIP IT", "YES", "NO", 120, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_INT(0, rig.chimes);  // silent
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  rig.tap(100);
  for (int i = 0; i < 200; ++i) {
    rig.now += kSampleMs;
    rig.presenter.onTilt(i < 20 ? 0.0f : 0.8f, rig.now);
  }
  TEST_ASSERT_TRUE(rig.ask.statusFor(id) == AskStatus::Pending);
  // Turned back over, the question is still there and can be answered.
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  rig.tap(500);
  TEST_ASSERT_EQUAL_STRING("NO", rig.ask.answer());
}

void test_presenter_ask_interrupting_a_replay_keeps_the_message_unread() {
  Rig rig;
  const uint16_t id = rig.say("the nightly build finished without errors");
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  rig.presenter.startAsk("NOW", "A", "B", 30, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());
  rig.tap(10);
  rig.run(kAskFlashMs + 100);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(id, rig.presenter.card()->id);
}

// Turning the bar over is a pick-up first (the raise fires well inside the
// flip's hold time), so face-down usually interrupts a replay that the same
// movement started. The message must not be swallowed.
void test_presenter_face_down_during_a_replay_keeps_the_message_unread() {
  Rig rig;
  const uint16_t id = rig.say("the nightly build failed on step four");
  rig.presenter.onRaise(rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  rig.run(400);
  rig.presenter.setFaceDown(true, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Dark);
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.unreadCount());
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.pendingCount());

  rig.run(60000, 500);
  rig.presenter.setFaceDown(false, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);  // in "1 NEW"
  TEST_ASSERT_TRUE(rig.queue.find(id)->unread);
  TEST_ASSERT_EQUAL_INT(2, rig.chimes);  // its arrival, then "something waited"

  // The menu's do-not-disturb cuts a replay short the same way.
  rig.run(kChimeMinGapMs);
  rig.say("another long message that needs a replay now");
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  rig.presenter.setManualDnd(true, rig.now);
  rig.tick();
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.pendingCount());
}

// A message reopened from the history list is a card that has been read. It
// gives way to anything new, and folds like any normal card.
void test_presenter_read_card_from_history_gives_way_to_new_messages() {
  Rig rig;
  const uint16_t old = rig.say("BUILD OK");
  rig.tap();
  rig.presenter.historyOpened();
  rig.presenter.replayFromHistory(old, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_FALSE(rig.presenter.card()->unread);
  rig.run(30000, 1000);
  TEST_ASSERT_EQUAL_UINT16(old, rig.presenter.card()->id);

  const uint16_t urgent = rig.say("PROD IS DOWN", Priority::Urgent);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(urgent, rig.presenter.card()->id);
  TEST_ASSERT_TRUE(rig.presenter.cardUrgent());
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.pendingCount());
  TEST_ASSERT_EQUAL_INT(1, rig.urgents);
  rig.run(kUrgentRebeepMs + 1000, 200);
  TEST_ASSERT_EQUAL_INT(2, rig.urgents);  // and it nags, as a visible urgent card does
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);

  // A normal message takes the screen from a read card too.
  rig.run(kChimeMinGapMs);
  rig.presenter.replayFromHistory(old, rig.now);
  rig.tick();
  const uint16_t normal = rig.say("tests are green");
  TEST_ASSERT_EQUAL_UINT16(normal, rig.presenter.card()->id);

  // During do-not-disturb the read card is not pushed out by what is waiting.
  rig.tap();
  rig.presenter.setManualDnd(true, rig.now);
  rig.say("held back for later");
  rig.presenter.replayFromHistory(old, rig.now);
  rig.run(5000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);
  TEST_ASSERT_EQUAL_UINT16(old, rig.presenter.card()->id);
}

// Requests are stamped by the HTTP handlers; the loop's own clock can be a
// millisecond behind them. Nothing that just arrived may be timed out by that.
void test_presenter_tick_older_than_the_request_keeps_ask_and_meters() {
  Rig rig;
  rig.run(4000);
  TEST_ASSERT_EQUAL_UINT16(1, rig.presenter.startAsk("SHIP IT", "YES", "NO", 120, rig.now + 1));
  rig.presenter.updateMeter(valueUpdate("train", 14, 50), rig.now + 1, kEpoch);
  rig.presenter.updateMeter(stateUpdate("build", LaneState::Done), rig.now + 1, kEpoch);
  rig.tick();  // at rig.now: 1 ms before the requests
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  TEST_ASSERT_TRUE(rig.ask.pending());
  TEST_ASSERT_EQUAL_UINT(2, rig.meters.count());
  TEST_ASSERT_EQUAL_INT(1, rig.successes);
  rig.run(1000);
  TEST_ASSERT_TRUE(rig.ask.pending());
  TEST_ASSERT_EQUAL_UINT(2, rig.meters.count());
  // Only the quiet "DONE" line: no "STALLED" message.
  TEST_ASSERT_EQUAL_UINT(1, rig.queue.count());
  TEST_ASSERT_EQUAL_STRING("build DONE IN 0S", rig.queue.newest(0)->text);
}

// The single-clock rule: handlers stamp with the loop's clock, but anything
// stamped a little AFTER a tick's now (a second clock read) must read as "just
// now" on every later tick, never as 49 days old.
void test_interleaved_stamps() {
  Rig rig;
  rig.run(2000);
  const uint32_t stamp = rig.now + 5;
  rig.presenter.updateMeter(valueUpdate("train", 14, 50), stamp, kEpoch);
  const uint16_t askId = rig.presenter.startAsk("SHIP IT", "YES", "NO", 120, stamp);
  const uint16_t messageId = rig.presenter.postMessage(Priority::Normal, "", "hello", stamp, kEpoch);
  TEST_ASSERT_TRUE(askId != 0);
  for (uint32_t end = rig.now + 10000; rig.now < end; rig.now += 20) {
    rig.tick();  // the first ticks are 5 ms BEFORE the stamps
    TEST_ASSERT_TRUE(rig.ask.statusFor(askId) == AskStatus::Pending);
    TEST_ASSERT_EQUAL_UINT(1, rig.meters.count());
    TEST_ASSERT_FALSE(MeterBoard::isStale(*rig.meters.displayLane(0), rig.now));
    TEST_ASSERT_NOT_NULL(rig.queue.find(messageId));
    TEST_ASSERT_TRUE(rig.queue.find(messageId)->unread);
  }
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Ask);
  TEST_ASSERT_EQUAL_UINT32(111, rig.ask.remainingSeconds(rig.now));  // 9995 ms gone, rounded up
}

void test_presenter_history_replay_and_clear() {
  Rig rig;
  const uint16_t shortId = rig.say("all good");
  rig.tap();
  const uint16_t longId = rig.say("the nightly build finished without errors");
  rig.presenter.historyOpened();
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.unreadCount());

  rig.presenter.replayFromHistory(longId, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Replay);
  rig.run(5000);
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);

  rig.presenter.replayFromHistory(shortId, rig.now);
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Card);  // short: shown, not paced
  TEST_ASSERT_FALSE(rig.presenter.cardUrgent());
  rig.tap();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);

  rig.presenter.replayFromHistory(9999, rig.now);  // unknown id: nothing
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);

  rig.presenter.replayFromHistory(longId, rig.now);
  rig.presenter.clearAll();
  rig.tick();
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
  TEST_ASSERT_EQUAL_UINT(0, rig.queue.count());
  TEST_ASSERT_NULL(rig.presenter.card());
}

void test_presenter_flood_never_leaves_a_dangling_card() {
  Rig rig;
  // Far more than the history holds, faster than anyone could read.
  for (int i = 0; i < 200; ++i) {
    char text[40];
    std::snprintf(text, sizeof(text), "flood message number %d of many", i);
    rig.say(text, (i % 7 == 0) ? Priority::Urgent : Priority::Normal);
    rig.run(40);
    const View view = rig.presenter.view();
    if (view == View::Card || view == View::Replay) {
      TEST_ASSERT_NOT_NULL(rig.presenter.card());
    }
    if (i % 13 == 0) {
      rig.tap();
    }
  }
  TEST_ASSERT_EQUAL_UINT(kHistorySize, rig.queue.count());
  // The speaker was not machine-gunned: 8 s of flood, a handful of alerts.
  TEST_ASSERT_TRUE(rig.chimes <= 2);
  TEST_ASSERT_TRUE(rig.urgents <= 4);
  // And it can always be drained back to idle.
  for (int i = 0; i < 60 && rig.presenter.view() != View::Idle; ++i) {
    rig.tap();
    rig.run(3000, 100);
  }
  TEST_ASSERT_TRUE(rig.presenter.view() == View::Idle);
}

void test_presenter_revision_changes_only_when_something_did() {
  Rig rig;
  rig.tick();
  const uint32_t idle = rig.presenter.revision();
  rig.run(5000);
  TEST_ASSERT_EQUAL_UINT32(idle, rig.presenter.revision());  // nothing to redraw
  rig.say("hello there");
  TEST_ASSERT_TRUE(rig.presenter.revision() != idle);
  const uint32_t card = rig.presenter.revision();
  rig.run(5000);
  TEST_ASSERT_EQUAL_UINT32(card, rig.presenter.revision());
  TEST_ASSERT_EQUAL_STRING("card", viewName(rig.presenter.view()));
}


// ---------------------------------------------------------------------------
// Screens: strings, ages, the replay anchor
// ---------------------------------------------------------------------------

void test_pager_strings_are_tiny_caps_and_short() {
  TEST_ASSERT_TRUE(strings::kStringCount > 30);
  for (size_t i = 0; i < strings::kStringCount; ++i) {
    const char *text = strings::kAllStrings[i];
    TEST_ASSERT_TRUE_MESSAGE(allInTinySet(text), text);
    TEST_ASSERT_TRUE_MESSAGE(std::strlen(text) <= lab::core::kTinyTextMaxChars, text);
    TEST_ASSERT_NULL_MESSAGE(std::strpbrk(text, "'=@[]|$^~{}"), text);
    for (size_t c = 0; text[c] != '\0'; ++c) {
      const bool formatSpec = c > 0 && text[c - 1] == '%';  // "%u"
      TEST_ASSERT_FALSE_MESSAGE(!formatSpec && text[c] >= 'a' && text[c] <= 'z', text);
    }
  }
}

void test_orp_index_boundaries() {
  // Mirrors DisplayManager orpOrdinalForLength: n <= 1 -> 0, <= 5 -> 1,
  // <= 9 -> 2, <= 13 -> 3, else 4.
  TEST_ASSERT_EQUAL_UINT(0, orpIndex("A"));
  TEST_ASSERT_EQUAL_UINT(1, orpIndex("ABCDE"));           // 5
  TEST_ASSERT_EQUAL_UINT(2, orpIndex("ABCDEF"));          // 6
  TEST_ASSERT_EQUAL_UINT(2, orpIndex("ABCDEFGHI"));       // 9
  TEST_ASSERT_EQUAL_UINT(3, orpIndex("ABCDEFGHIJ"));      // 10
  TEST_ASSERT_EQUAL_UINT(3, orpIndex("ABCDEFGHIJKLM"));   // 13
  TEST_ASSERT_EQUAL_UINT(4, orpIndex("ABCDEFGHIJKLMN"));  // 14
  // Counted over word characters: leading punctuation is skipped.
  TEST_ASSERT_EQUAL_UINT(2, orpIndex("\"hello"));
  TEST_ASSERT_EQUAL_UINT(1, orpIndex("hi!"));
  TEST_ASSERT_EQUAL_UINT(0, orpIndex(""));
  TEST_ASSERT_EQUAL_UINT(0, orpIndex("..."));
  TEST_ASSERT_EQUAL_UINT(0, orpIndex(nullptr));
}

void test_replay_scale_keeps_the_orp_in_place() {
  // Short words: the largest scale, every ORP letter's left edge at 256.
  TEST_ASSERT_EQUAL_INT(kReplayScaleMax, replayTinyScale("go now"));
  const int scale = replayTinyScale("go now");
  TEST_ASSERT_EQUAL_INT(kReplayAnchorX, replayWordX("go", scale) + 1 * kTinyGlyphAdvance * scale);
  TEST_ASSERT_EQUAL_INT(kReplayAnchorX, replayWordX("now", scale) + 1 * kTinyGlyphAdvance * scale);
  // One long word lowers the scale for the whole message.
  const int smaller = replayTinyScale("go international");
  TEST_ASSERT_TRUE(smaller < kReplayScaleMax && smaller >= kReplayScaleMin);
  const int x = replayWordX("international", smaller);
  TEST_ASSERT_TRUE(x >= kReplayLeftPx);
  TEST_ASSERT_TRUE(x + tinyTextWidth(13, smaller) <= kReplayRightPx);
  // A word that cannot fit anchored at 4 is shifted back inside the margins.
  const char *huge = "ABCDEFGHIJKLMNOPQRSTUVWX";  // 24: the longest token
  TEST_ASSERT_EQUAL_INT(kReplayScaleMin, replayTinyScale(huge));
  const int hx = replayWordX(huge, kReplayScaleMin);
  TEST_ASSERT_TRUE(hx >= kReplayLeftPx);
  TEST_ASSERT_TRUE(hx + tinyTextWidth(24, kReplayScaleMin) <= kReplayRightPx);
}

void test_message_age_format() {
  MessageQueue queue;
  queue.push(Priority::Normal, "", "fresh", 1000, kEpoch);
  char age[20];
  formatMessageAge(*queue.newest(0), 30000, kEpoch, age, sizeof(age));
  TEST_ASSERT_EQUAL_STRING("NOW", age);
  formatMessageAge(*queue.newest(0), 1000 + 125000, kEpoch, age, sizeof(age));
  TEST_ASSERT_EQUAL_STRING("2M AGO", age);
  // From an earlier session with the clock unset: no age at all.
  queue.restore(Priority::Normal, "", "old", 0);
  TEST_ASSERT_EQUAL_UINT(0, formatMessageAge(*queue.newest(0), 5000, kEpoch, age, sizeof(age)));
  TEST_ASSERT_EQUAL_STRING("", age);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_queue_hands_out_urgent_first_then_oldest);
  RUN_TEST(test_queue_urgent_only_skips_normal);
  RUN_TEST(test_queue_unread_count_and_mark_all_read);
  RUN_TEST(test_queue_history_ring_wraps_at_twenty);
  RUN_TEST(test_queue_clamps_long_text_and_title);
  RUN_TEST(test_queue_restore_is_read_and_logged);
  RUN_TEST(test_message_age_only_when_known);
  RUN_TEST(test_priority_parsing);
  RUN_TEST(test_log_line_round_trip);
  RUN_TEST(test_log_line_longest_message_fits_and_empty_title);
  RUN_TEST(test_log_line_rejects_damage);

  RUN_TEST(test_meter_create_update_and_label);
  RUN_TEST(test_meter_rejects_bad_requests);
  RUN_TEST(test_meter_remove_with_v_minus_one);
  RUN_TEST(test_meter_eviction_prefers_least_recent_finished);
  RUN_TEST(test_meter_eta_is_linear_within_five_percent);
  RUN_TEST(test_meter_eta_unknown_cases);
  RUN_TEST(test_meter_done_detection_and_duration);
  RUN_TEST(test_meter_restart_after_done_is_a_new_run);
  RUN_TEST(test_meter_indeterminate_lane_keeps_elapsed_time);
  RUN_TEST(test_meter_stale_then_exactly_one_stall_alert);
  RUN_TEST(test_meter_finished_and_abandoned_lanes_leave);
  RUN_TEST(test_meter_clear_inactive_keeps_running_lanes);
  RUN_TEST(test_meter_state_lane_with_a_heartbeat_never_stalls);
  RUN_TEST(test_meter_tick_older_than_the_update_removes_nothing);
  RUN_TEST(test_lane_state_parsing);
  RUN_TEST(test_url_decodes_percent_and_plus);
  RUN_TEST(test_url_clamps_at_five_hundred_characters);
  RUN_TEST(test_url_rejects_malformed_escapes_without_overrun);
  RUN_TEST(test_form_field_lookup);

  RUN_TEST(test_fold_ascii_whitespace_and_trim);
  RUN_TEST(test_fold_typography_latin1_and_unknown);
  RUN_TEST(test_fold_survives_invalid_utf8);
  RUN_TEST(test_fold_clamps_to_max_chars);
  RUN_TEST(test_fold_uses_the_firmware_map);
  RUN_TEST(test_tiny_set_and_scale);
  RUN_TEST(test_two_line_break_for_a_long_question);
  RUN_TEST(test_duration_format);
  RUN_TEST(test_text_buf_json_and_truncation);

  RUN_TEST(test_words_split_on_whitespace);
  RUN_TEST(test_card_layout_one_two_partial);
  RUN_TEST(test_words_long_tokens_are_ellipsized_at_twenty_four);
  RUN_TEST(test_first_words);
  RUN_TEST(test_pacer_timing);

  RUN_TEST(test_ask_pending_then_answered_by_tap);
  RUN_TEST(test_ask_second_ask_is_refused_while_pending);
  RUN_TEST(test_ask_expires);
  RUN_TEST(test_ask_tick_older_than_the_question_does_not_expire_it);
  RUN_TEST(test_ask_tilt_answers_after_being_level);
  RUN_TEST(test_ask_tap_only_ignores_tilt);
  RUN_TEST(test_ask_tilt_requires_prior_level);
  RUN_TEST(test_ask_tilt_needs_an_unbroken_hold);

  RUN_TEST(test_flip_never_fires_uncalibrated);
  RUN_TEST(test_flip_needs_the_hold_time);
  RUN_TEST(test_flip_respects_the_stored_sign);
  RUN_TEST(test_z_learn_5s_flat_still);
  RUN_TEST(test_z_learn_needs_a_tap_screen_up);
  RUN_TEST(test_elapsed_reads_weeks_and_tolerates_small_future_stamps);
  RUN_TEST(test_status_json_worst_case_fits);
  RUN_TEST(test_raise_fires_on_pick_up_not_on_a_knock);
  RUN_TEST(test_raise_ignores_a_gap_in_the_stream);

  RUN_TEST(test_chime_once_per_ten_seconds);
  RUN_TEST(test_chime_burst_of_five_collapses);
  RUN_TEST(test_chime_urgent_is_separate);

  RUN_TEST(test_reconnect_waits_then_retries_periodically);
  RUN_TEST(test_access_key_parsing_and_matching);
  RUN_TEST(test_sample_watchdog_notices_a_silent_sensor_and_its_return);

  RUN_TEST(test_five_lanes);
  RUN_TEST(test_eviction_spares_waiting);
  RUN_TEST(test_waiting_exempt_from_stale_stall);
  RUN_TEST(test_failed_lane_sticks_until_tap);
  RUN_TEST(test_presenter_starts_idle_and_dims);
  RUN_TEST(test_dim_any_view);
  RUN_TEST(test_presenter_short_message_is_a_static_card);
  RUN_TEST(test_card_folds_after_45s);
  RUN_TEST(test_urgent_never_folds_stops_pulsing);
  RUN_TEST(test_presenter_long_message_waits_then_replays_on_tap);
  RUN_TEST(test_presenter_pick_up_starts_the_replay);
  RUN_TEST(test_presenter_quiet_is_history_only);
  RUN_TEST(test_presenter_urgent_pulses_rebeeps_and_clears_on_tap);
  RUN_TEST(test_burst_leaves_no_card);
  RUN_TEST(test_presenter_face_down_queues_then_flushes_urgent_first);
  RUN_TEST(test_presenter_face_down_takes_back_the_card_on_screen);
  RUN_TEST(test_presenter_many_messages_during_dnd_collapse);
  RUN_TEST(test_presenter_manual_dnd_is_silent_with_the_screen_on);
  RUN_TEST(test_presenter_meters_done_failed_and_stall_message);
  RUN_TEST(test_lane_done_posts_quiet_history);
  RUN_TEST(test_waiting_chime_needs_60s_run);
  RUN_TEST(test_presenter_ask_tap_tilt_and_expiry);
  RUN_TEST(test_ask_expired_hold);
  RUN_TEST(test_tilt_progress);
  RUN_TEST(test_presenter_ask_while_face_down_ignores_tilt_and_touch);
  RUN_TEST(test_presenter_ask_interrupting_a_replay_keeps_the_message_unread);
  RUN_TEST(test_presenter_face_down_during_a_replay_keeps_the_message_unread);
  RUN_TEST(test_presenter_read_card_from_history_gives_way_to_new_messages);
  RUN_TEST(test_presenter_tick_older_than_the_request_keeps_ask_and_meters);
  RUN_TEST(test_interleaved_stamps);
  RUN_TEST(test_presenter_history_replay_and_clear);
  RUN_TEST(test_presenter_flood_never_leaves_a_dangling_card);
  RUN_TEST(test_presenter_revision_changes_only_when_something_did);

  RUN_TEST(test_pager_strings_are_tiny_caps_and_short);
  RUN_TEST(test_orp_index_boundaries);
  RUN_TEST(test_replay_scale_keeps_the_orp_in_place);
  RUN_TEST(test_message_age_format);
  return UNITY_END();
}
