# Light Brush

Lab > Light Brush turns the bar into a light-painting wand. Stand it upright,
sweep it past a camera that is holding its shutter open, and the picture (a
short text, a line from the open book, or a pattern) is played one column at a
time through a thin lit slit, so it hangs in the air in the photo.

**Status: compiled and host-tested only. It has never run on the device.**
Everything under "First session" below is still to be done.

## What you need

- **A dark room.** The panel is an LCD: its black still glows a little, and any
  room light washes the picture out.
- **A 2-4 second exposure.** A phone needs a slow-shutter or "light trail" app;
  the stock camera will not do it. Put the camera on something solid.
- **0.5 to 2 m between bar and lens.** The ribbon of light is only as tall as
  the screen is long: about 86 mm (about 70 mm with the grip inset on).
- The **screen faces the lens**, long side vertical, for the whole sweep.

## Using it

Setup screen (swipe to move, tap to change):

| Row | Does |
|---|---|
| PAINT | arms. The row also says which way to sweep, as the camera sees it ("camera view") |
| Text | opens the keyboard; up to 24 characters, upper case |
| Source | Text, Book line (first 24 characters of the current sentence), Rainbow, Comet, Test card |
| Pace | Gyro, Timed 3 s, Timed 6 s |
| Advanced | Slit (16 or 48 px), Sweep (70 or 90 degrees), Colour (white or rainbow by column), Mirror, Flip top end, Grip inset |
| Back | to the Lab list |
| last row | status: the last pass (`LAST SWEEP 2.1 S  58 DEG  71/71 COLS`), a problem, or a hint |

A row acts on a quick tap only. A finger that rests on the glass and then
lifts does nothing, because the bar is held by its screen.

**BOOT on the setup screen arms**, the same as tapping PAINT: the screen faces
the camera while you paint, and BOOT is on the side facing you. This is the one
place Light Brush differs from the other Lab modes, where BOOT goes back to the
Lab list. To leave, use the Back row or PWR (main menu); BOOT hold is standby
as usual.

Once armed the screen is black and stays black; follow the sound:

1. Three short beeps one second apart, each with a dim red flash of the slit
   (so it also works with no speaker). **Hold the bar steady and upright for
   the last second**: the gyro is zeroed and "up" is measured here. A normal
   hand-held hold is meant to be enough; the bar must not be on its way
   somewhere.
2. One higher, longer note: ready. Open the shutter.
   - Gyro pace: painting starts when you start sweeping, and follows your hand.
   - Timed pace: painting starts on the note and runs for 3 or 6 seconds.
3. Two lower notes: done.

A **low buzz** instead means the run stopped on a problem and the bar is back
on its setup screen: turn it round and read the last row.

After a pass it is ready again without a touch. Gyro pace: hold steady for a
second and it goes straight back to "ready" (the higher note); only a sweep in
the **same direction as the first one** starts a pass, so carrying the bar back
does not paint. If it is not held steady within 15 s it buzzes and returns to
setup. Timed pace waits a second and counts down again, gyro or no gyro; after
10 passes in a row it returns to setup.

"Ready" lasts 15 s from its note. Twitches that are too small to be a sweep do
not paint and do not extend it.

While armed, touch is ignored (your hand is on the glass) and BOOT or PWR
stops and returns to setup. BOOT hold does nothing, so a tight grip cannot
send the bar to standby in the middle of a sweep.

Pace is overridden in three cases, and the Pace row says why: a text longer
than 12 letters and a book line are always Timed 6 s (too many columns for a
hand sweep), and with no working gyro everything is timed
(`GYRO UNAVAILABLE - TIMED ONLY`).

## Messages

| On the status row | Means |
|---|---|
| `HOLD STILL - COULD NOT ZERO THE GYRO` | (with a buzz) the bar never stayed steady for 0.6 s within 3 s of the countdown ending. The serial line `[lab-brush] bias not captured: spread ... drift ...` says by how much: if a steady hand keeps failing, raise `kBiasMaxSpreadDps` (spread) or `kBiasMaxDriftDps` (drift) |
| `NO SWEEP FOR 15 S - BACK TO SETUP` | ready, but no sweep started within 15 s (nothing faster than 20 degrees per second, or only twitches) |
| `NOT HELD STILL FOR 15 S - BACK TO SETUP` | (with a buzz) gyro pace, after a pass: the bar was never steady for a second, so there was no repeat take |
| `MOTION SENSOR STOPPED - TRY AGAIN` | (with a buzz) no gyro reading for half a second; see `[lab-imu]` on serial |
| `GYRO UNAVAILABLE - TIMED ONLY` | the gyro did not start; timed pace still works. Every PAINT tries the gyro again. Check Lab > Motion check |
| `NO BOOK LINE - OPEN A BOOK FIRST` | the reader has no sentence to offer |
| `... COLS - SLOWER` | the sweep went over columns it could not show (fewer than 90% of them): it outran 60 columns per second |
| `... COLS - WIDER` | every column it went over was shown, but the sweep stopped short of the set angle (see `DEG`): sweep further, or set Advanced > Sweep to what your arm does |
| `SETTING NOT SAVED - STORAGE ERROR` | the change applies until power off only |
| Back row: `no speaker: watch red flashes` | the Lab audio path did not start |

## First session (nothing here has been tried yet)

Do Lab > Motion check first (see `docs/lab-modes.md`): `GYRO OK`, and the dot
rolls to the low end.

1. **Test card, Timed 3 s.** No gyro involved, so this checks the display side
   alone. In the photo:
   - the **red line must be the top edge**. If it is at the bottom, turn on
     Advanced > Flip top end. (If it is wrong only some of the time, the bar was
     not upright when the countdown ended; the threshold is `kUprightMinG`.)
   - the **yellow block must be at the start side** and the picture must not be
     mirrored. If it is, sweep the other way or turn on Advanced > Mirror.
   - the white ticks (every 10th column) should be evenly spaced if your hand
     speed was even. The dotted green line shows single columns.
   - nothing lit below the picture: that is the grip inset (`kGripInsetPx`).
   - too dim or too thin: Advanced > Slit: Mid 48 px. Smeared sideways: keep
     the thin slit, sweep slower, or move the camera back.
2. **Text, Timed 3 s**, then **Gyro**. Gyro pace needs one tuning pass with the
   camera:
   - letters stretched at one end and squeezed at the other: the real sweep is
     not the angle that is set. Read `DEG` on the status row and change
     Advanced > Sweep, or `kSweepDegDefault`.
   - the whole text leans or smears in the sweep direction, more when you move
     faster: change `kLatencyMs` (the time from reading the gyro to light
     leaving the panel).
   - `COLS` short of the total with `- SLOWER`: sweep slower, use fewer
     letters, or check the `flush` time in the serial line below. With
     `- WIDER` the speed was fine and the sweep was short.
   - `HOLD STILL` on a hand-held bar: the stillness limits are estimates
     (sensor noise plus hand tremor), not measurements. Watch the gyro rate in
     Lab > Motion check while holding the bar the way you paint, and set
     `kBiasMaxSpreadDps` above the swing you see.
3. After each pass the serial log has one line, the only output while armed:
   `[lab-brush] pass 1: done 1560 ms 70 deg 71/71 cols dir +1 flush 3400 us imu 108 Hz`.
   `flush` is the slowest slit redraw of the pass (it sets the real column
   rate if it is over 16.7 ms) and `imu` is the sample rate the loop achieved.

## Tuning constants

All in `src/lab/lightbrush/core/LightBrushTuning.h`.

| Constant | Value | What it changes |
|---|---|---|
| `kLatencyMs` | 30 | lead added to the angle (`rate x latency`) |
| `kSweepDegDefault` / `kSweepDegMax` | 70 / 90 | sweep the arc correction assumes |
| `kMinPaintRateDps` | 6 | below this the slit is black |
| `kStartRateDps`, `kStartHoldMs` | 20, 50 | what counts as the start of a sweep |
| `kDirLatchDeg` | 3 | angle after which the direction is fixed |
| `kStallRateDps`, `kStallMs`, `kStallMinProgress` | 5, 600, 0.30 | a stopped sweep (under 3 degrees of movement in 600 ms) ends the pass; before 30% it is a false start and the bar stays ready |
| `kBacktrackToleranceDeg` | 0.5 | how far the angle may wobble back before the slit goes dark |
| `kBiasWindowMs`, `kBiasRetryMs` | 600, 3000 | how long the bar must be steady to zero the gyro, and how long it gets to manage it |
| `kBiasMaxSpreadDps` | 6 | steady: no gyro axis may swing more than this (max - min) in the window. Tremor has to fit under it |
| `kBiasMaxDriftDps` | 1 | steady: no axis' average may shift more than this between the two halves of the window (a bar still settling). Also the largest bias error let through |
| `kMaxColumnsPerSec` | 60 | redraw cap; the measured redraw time also limits it |
| `kMaxSampleGapMs` | 50 | a longer gap between gyro samples is not integrated |
| `kArmTimeoutMs`, `kRearmStillMs`, `kTimedMaxPasses` | 15000, 1000, 10 | waiting and repeat behaviour |
| `kErrorHz`, `kErrorNoteMs`, `kCueTailMs` | 220, 400, 100 | the failure buzz; how long the speaker is left on after the last cue so its end is not cut |
| `kSlitThinPx`, `kSlitMidPx`, `kGripInsetPx`, `kUprightMinG` | 16, 48, 120, 0.5 | geometry |

## How it works

- The UI stays in the reader's landscape orientation; image rows run along the
  long side and the slit is a band across the short side, centred on y 86. One
  column is one `DisplayManager::flushColumnsDirect` call of 640 x 16 pixels.
  The backlight is set to 100% once at arming and never touched per column.
- Gyro pace: `yawRate = dot(gyro - bias, gravityUnit)`, the turn about the
  vertical, which does not depend on how the chip is mounted. It is integrated
  with the real time between samples. Only motion in the direction latched in
  the first 3 degrees paints, so the gyro's handedness cannot mirror the text.
- The column comes from the swept angle through an arc correction
  (`core/ArcMap.h`): the camera sees the swing side-on, so columns are spaced by
  the sine of the angle and come out even in the photo.
- Columns are never queued. Whatever column the angle is on when a redraw is
  due is drawn; a sweep that is too fast skips columns rather than lagging.

Preference keys: `lb_text`, `lb_src`, `lb_pace`, `lb_slit`, `lb_sweep`,
`lb_color`, `lb_mirror`, `lb_flip`, `lb_grip`. It also reads `lab_xflip`.

Files, all under `src/lab/lightbrush/`: `LightBrushMode.cpp` (state machine),
`LightBrushMenu.*` (setup rows and messages), `LightBrushSlit.h` (drawing),
`LightBrushSettings.*` (preferences), `core/` (all the logic, Arduino-free).
Host tests: `test/test_lab_lightbrush` (`pio test -e native_test`); set
`LAB_ARTIFACT_DIR` to get `lightbrush_source.ppm` and
`lightbrush_exposure.ppm`, the simulated photo of an uneven sweep.

Not built: image (BMP) import, even-exposure backlight control, painting on
the return swing.
