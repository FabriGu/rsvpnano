#include "RainstickTestSupport.h"

// Host self-check for the Rainstick pick: the sand simulation, the column
// raster and the synthesiser, with no hardware.
//
//   test_sand.cpp       conservation, exclusion, stillness, hysteresis, pours,
//                       intensity, determinism, step clock, raster, peg glow,
//                       the timer neck and a timed drain
//   test_timer.cpp      the sand timer states, metering and catch-up
//   test_synth.cpp      0.45 full-scale limit, silence, pitch, bed, thunder,
//                       gentle-hit level, trigger caps, voice stealing
//   test_artifacts.cpp  rainstick.wav + ten PPM frames, only when asked:
//
//   LAB_ARTIFACT_DIR=/tmp/rainstick pio test -e native_test -f test_lab_rainstick

void setUp() {}
void tearDown() {}

int main(int, char **) {
  UNITY_BEGIN();
  rainstick_test::runSandTests();
  rainstick_test::runTimerTests();
  rainstick_test::runSynthTests();
  rainstick_test::runArtifactTests();
  return UNITY_END();
}
