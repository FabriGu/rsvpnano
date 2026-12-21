#include "RainstickTestSupport.h"

// The sand timer on its own: states, metering, the catch-up cap and the
// remaining time (the drain through a real neck is in test_sand.cpp); and the
// note runs the mode plays for TIME UP and a material preview.

namespace rainstick_test {

namespace {

void test_timer_off() {
  SandTimer timer;
  timer.configure(0);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Off);
  const SandTimer::Step step = timer.update(1.0f, kGrainCount, 1000);
  TEST_ASSERT_EQUAL_INT(0, step.meters);
  TEST_ASSERT_FALSE(step.done);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Off);
  TEST_ASSERT_EQUAL_UINT32(0, timer.remainingMs());
}

void test_timer_states_and_metering() {
  SandTimer timer;
  timer.configure(60000);
  TEST_ASSERT_EQUAL_UINT32(25, timer.intervalMs());
  TEST_ASSERT_TRUE(timer.state() == TimerState::Idle);
  TEST_ASSERT_EQUAL_UINT32(60000, timer.remainingMs());  // before any run: the fuller side

  // Lying flat, or tipped with nothing uphill: still Idle.
  TEST_ASSERT_EQUAL_INT(0, timer.update(0.2f, kGrainCount, 0).meters);
  TEST_ASSERT_FALSE(timer.tippedEmpty());
  TEST_ASSERT_EQUAL_INT(0, timer.update(-1.0f, kGrainCount, 10).meters);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Idle);
  TEST_ASSERT_TRUE(timer.tippedEmpty());  // stood on end, sand end down: the footer says turn it over

  // Stood on end, sand on top: Running, one grain per 25 ms toward +x.
  SandTimer::Step step = timer.update(0.45f, kGrainCount, 100);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Running);
  TEST_ASSERT_EQUAL_INT(0, step.meters);
  step = timer.update(1.0f, kGrainCount, 124);
  TEST_ASSERT_EQUAL_INT(0, step.meters);
  step = timer.update(1.0f, kGrainCount, 125);
  TEST_ASSERT_EQUAL_INT(1, step.meters);
  TEST_ASSERT_EQUAL_INT(1, step.meterDir);
  step = timer.update(1.0f, kGrainCount - 1, 180);  // 55 ms later: two more, 5 ms carried
  TEST_ASSERT_EQUAL_INT(2, step.meters);
  step = timer.update(1.0f, kGrainCount - 3, 200);
  TEST_ASSERT_EQUAL_INT(1, step.meters);
  TEST_ASSERT_EQUAL_UINT32((kGrainCount - 3) * 25u, timer.remainingMs());

  // Laid flat: Paused, nothing metered however long it lies there.
  step = timer.update(0.3f, kGrainCount - 4, 210);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Paused);
  TEST_ASSERT_EQUAL_INT(0, timer.update(0.3f, kGrainCount - 4, 9000).meters);
  TEST_ASSERT_EQUAL_UINT32((kGrainCount - 4) * 25u, timer.remainingMs());

  // Tipped again: Running, with no catch-up for the pause.
  step = timer.update(0.9f, kGrainCount - 4, 10000);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Running);
  TEST_ASSERT_EQUAL_INT(0, step.meters);
  TEST_ASSERT_EQUAL_INT(1, timer.update(0.9f, kGrainCount - 4, 10025).meters);

  // A stall: at most kTimerMaxMeters at once, and the rest is not owed.
  step = timer.update(0.9f, kGrainCount - 5, 11025);  // 40 intervals late
  TEST_ASSERT_EQUAL_INT(kTimerMaxMeters, step.meters);
  TEST_ASSERT_EQUAL_INT(0, timer.update(0.9f, kGrainCount - 9, 11030).meters);
  TEST_ASSERT_EQUAL_INT(1, timer.update(0.9f, kGrainCount - 9, 11050).meters);

  // The uphill side empties: done for exactly one update, then Done stays.
  step = timer.update(0.9f, 0, 12000);
  TEST_ASSERT_TRUE(step.done);
  TEST_ASSERT_EQUAL_INT(0, step.meters);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Done);
  TEST_ASSERT_EQUAL_UINT32(0, timer.remainingMs());
  TEST_ASSERT_FALSE(timer.update(0.9f, 0, 12100).done);
  TEST_ASSERT_FALSE(timer.update(0.1f, 0, 12200).done);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Done);

  // Turned over: Running toward -x with the whole timer ahead.
  step = timer.update(-0.9f, 0, 13000);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Running);
  TEST_ASSERT_EQUAL_UINT32(60000, timer.remainingMs());
  step = timer.update(-0.9f, 0, 13025);
  TEST_ASSERT_EQUAL_INT(1, step.meters);
  TEST_ASSERT_EQUAL_INT(-1, step.meterDir);
  step = timer.update(-0.9f, kGrainCount, 14000);
  TEST_ASSERT_TRUE(step.done);
}

void test_timer_edges() {
  SandTimer timer;
  timer.configure(60000);
  timer.update(1.0f, 1, 0);  // Running toward +x with one grain left on top
  TEST_ASSERT_TRUE(timer.state() == TimerState::Running);
  TEST_ASSERT_FALSE(timer.tippedEmpty());
  TEST_ASSERT_EQUAL_INT(1, timer.update(1.0f, 1, 25).meters);

  // Laid flat on the very next update, the top side already empty: Done, not
  // a Paused that tipping could never leave.
  SandTimer::Step step = timer.update(0.1f, 0, 30);
  TEST_ASSERT_TRUE(step.done);
  TEST_ASSERT_TRUE(timer.state() == TimerState::Done);

  // Back from the options list: the time away is not metered.
  timer.configure(60000);
  timer.update(1.0f, kGrainCount, 1000);
  TEST_ASSERT_EQUAL_INT(1, timer.update(1.0f, kGrainCount, 1025).meters);
  timer.resume(60000);
  TEST_ASSERT_EQUAL_INT(0, timer.update(1.0f, kGrainCount - 1, 60010).meters);
  TEST_ASSERT_EQUAL_INT(1, timer.update(1.0f, kGrainCount - 1, 60025).meters);
}

void test_timer_durations() {
  TEST_ASSERT_EQUAL_UINT32(0, kTimerDurationsMs[0]);
  for (int i = 1; i < kTimerSettings; ++i) {
    SandTimer timer;
    timer.configure(kTimerDurationsMs[i]);
    // A whole number of milliseconds per grain, so the timer is exact.
    TEST_ASSERT_EQUAL_UINT32(kTimerDurationsMs[i], timer.intervalMs() * kGrainCount);
    TEST_ASSERT_EQUAL_UINT32(kTimerDurationsMs[i], timer.remainingMs());
  }
}

void test_note_runs() {
  // TIME UP: 8 ascending notes 90 ms apart, played twice; the preview: four
  // notes 70 ms apart. A note comes out exactly when it is due.
  const struct {
    NoteRun run;
    int count;
    uint32_t gapMs;
  } cases[] = {{kDoneRun, 16, 90}, {kPreviewRun, 4, 70}};
  for (const auto &c : cases) {
    NoteSchedule schedule;
    schedule.start(c.run, 1000);
    int played = 0;
    for (uint32_t t = 1000; t < 1000 + 20 * c.gapMs; ++t) {
      Impact note;
      while (schedule.next(t, note)) {
        TEST_ASSERT_EQUAL_UINT32(1000 + static_cast<uint32_t>(played) * c.gapMs, t);
        TEST_ASSERT_EQUAL_UINT16(c.run.x0 + c.run.dx * (played % c.run.period), note.xCell);
        TEST_ASSERT_LESS_THAN_UINT16(kImpactXCells, note.xCell);
        TEST_ASSERT_EQUAL_UINT8(c.run.energy, note.energy);
        TEST_ASSERT_TRUE(note.kind == ImpactKind::Peg);
        ++played;
      }
    }
    TEST_ASSERT_EQUAL_INT(c.count, played);
    TEST_ASSERT_FALSE(schedule.active());
  }
  // Ascending, twice.
  for (int k = 1; k < 8; ++k) {
    TEST_ASSERT_TRUE(kDoneRun.x0 + kDoneRun.dx * k > kDoneRun.x0 + kDoneRun.dx * (k - 1));
  }
  TEST_ASSERT_EQUAL_UINT8(8, kDoneRun.period);
  // Nothing before the start, and an idle schedule plays nothing.
  NoteSchedule idle;
  Impact note;
  TEST_ASSERT_FALSE(idle.next(5000, note));
  idle.start(kPreviewRun, 5000);
  TEST_ASSERT_FALSE(idle.next(4999, note));
}

}  // namespace

void runTimerTests() {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_timer_off);
  RUN_TEST(test_timer_states_and_metering);
  RUN_TEST(test_timer_edges);
  RUN_TEST(test_timer_durations);
  RUN_TEST(test_note_runs);
}

}  // namespace rainstick_test
