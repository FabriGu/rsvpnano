# Light Brush

Lab > Light Brush turns the bar into a light-painting wand. Stand it upright,
sweep it past a camera that is holding its shutter open, and the picture (a
short text or a pattern) plays one column at a time through a thin lit slit,
so it hangs in the air in the photo.

**Status: compiled and host-tested only. It has never run on the device.**
Everything under "First session" below is still to be done.

Framework contract and shared helpers: [../lab-modes.md](../lab-modes.md).

## What you need

- **A dark room.** The panel is an LCD: its black still glows a little. While
  armed and not painting the backlight drops to 1%, but room light still
  washes the picture out.
- **A 2-4 second exposure.** On an iPhone, take a Live Photo and pick the
  Long Exposure effect afterwards. Any slow-shutter or "light trail" app works
  too. Put the camera on something solid.
- **0.5 to 2 m between bar and lens.** The ribbon of light is only as tall as
  the picture part of the bar: about 70 mm (520 px; the 120 px at the hand end
  always stay dark).
- The **screen faces the lens**, long side vertical, for the whole sweep.

## Screens

### Setup (opens first)

```
LIGHT BRUSH                                   NO GYRO - TIMED ONLY
+------------------------------------------------------------------+
|        [ the strip, exactly as the photo will read it ]          |
+------------------------------------------------------------------+
              TEXT  TIMED 3 S  YOUR RIGHT TO LEFT
          TIMED  3.0 S  29/29 COLS  TAKE 3
TAP TO PAINT - SWIPE UP FOR OPTIONS                             1/4
```

- **Preview**: the strip on a black panel, column 0 on the left, row 0 on top,
  5 to 8 px cells with a 1 px dark line between rows. It is built when the mode
  opens and whenever the source, text or colour changes, never at arm, so what
  you see is what paints (a Comet only changes when it is rebuilt).
- **Info line**: the source and the take. Gyro pace: `SWING <S> DEG`, the
  swing the picture is spread over (1 degree per column, 1.5 with Width:
  Wide, clamped to 20-90; Rainbow and Comet are 60 columns, so 60 or 90).
  Timed pace: `TIMED 3 S  YOUR RIGHT TO LEFT`, the way to walk the bar from
  behind it. It is the same with Mirror on: Mirror reverses the column order,
  never the walk.
- **Result line**: before the first take the camera hint, then the last take
  (see "After a take") or a problem.
- **Header right**: degraded states in red, `NO GYRO - TIMED ONLY` and
  `NO SPEAKER - SEE FLASHES` (the countdown and the slit flashes still show),
  every 4 s in turn if both apply; otherwise the battery label.

| Gesture | Does |
|---|---|
| Swipe left / right | next / previous source: Text, Rainbow, Comet, Test card (a tick, saved) |
| Swipe up or down | Options |
| Quick tap | arms (only a quick tap: the bar is held by its glass) |
| BOOT tap / PWR tap / BOOT hold | Lab list / main menu / standby (the Lab defaults) |

### Options

| Row | Values |
|---|---|
| Text | opens the keyboard; up to 15 characters, upper case. Saving a text also switches the source to Text |
| Pace | Gyro, or Timed 3 s. `Timed (no gyro)` when the gyro did not start |
| Colour | White, or Rainbow by column (Text only) |
| Width | Normal (1 degree per column) or Wide (1.5). The swing stops at 90 degrees, so Wide adds little to a text near 15 characters |
| Slit | Thin (16 px) or Wide (48 px) |
| Latency | 0, 15, 30, 45, 60 ms: how far ahead of the gyro the slit draws |
| Mirror | reverses the column order, so the photo is mirrored in either pace (the fix if the camera or app mirrors it) |
| Flip top end | swaps which end of the bar is the top of the picture |
| Back | to Setup (so does BOOT) |

A value row changes on a quick tap, with a confirm beep. Nothing on this list
arms.

### Armed

The screen is black and stays black; follow the sound.

1. **Countdown**: three beats one second apart, each with a dim red flash of
   the slit (so it also works with no speaker). **Hold the bar steady and
   upright for the last second**: the gyro is zeroed and "up" is measured here.
2. **Go** (a higher, longer note): open the shutter.
   - Gyro pace: painting starts when you start sweeping and follows your hand.
     Either direction works: the order flips itself so the photo reads left
     to right.
   - Timed pace: the slit stays dark for half a second, then paints for 3 s.
     Walk the bar your right to left (camera-left to camera-right), with
     Mirror on or off.
3. **The verdict**, one cue per take:

| Cue | Take |
|---|---|
| Three rising notes | good (or a timed take) |
| Two equal notes | painted, but too fast or too short: read the result line |
| Low buzz | failed: the bar is back on Setup with the reason |

After a take it re-arms without a touch. Gyro pace: hold it steady for a second
and it is ready again (the Go note); only a sweep in the **same direction as
the first one** starts a take, so carrying the bar back does not paint. Not
steady within 15 s: buzz, back to Setup. Timed pace waits a second and counts
down again; after 10 takes in a row it returns to Setup. "Ready" lasts 15 s
from its note; twitches too small to be a sweep neither paint nor extend it.
If it runs out after at least one take, that is the end of the session, not
a fault: two equal notes (the Done cue), back to Setup, and the result line
keeps the last take. With no take yet it is `NO SWEEP` and the low buzz.

While armed, touch is ignored, BOOT or PWR tap stops (a tick) and returns to
Setup, and BOOT hold does nothing, so a tight grip cannot send the bar to
standby mid-sweep. The backlight is full only during the countdown, while
the slit paints, and from the moment a sweep that may start a take begins
(on a repeat take only one in the first take's direction, so the carry-back
stays dark). The timed half-second lead-in is dark too, until 50 ms before
column 0 (`kTimedBacklightLeadMs`). Otherwise it is at 1%.

## Solo recipe

1. Camera on a tripod, 10 s self-timer (or a remote), long exposure.
2. Tap the screen, walk into place during the countdown, hold still on the
   last beat.
3. Swing. For the next take just hold still again: gyro pace re-arms by
   itself.

## After a take

| Result line | Means |
|---|---|
| `GOOD  2.1 S  58 DEG  58/58 COLS  TAKE 3` | every column shown |
| `TOO FAST  ...` | the sweep went over columns the display could not show (under 90% shown). Above 60 degrees per second at 1 degree per column, columns are skipped: sweep slower |
| `SWING WIDER  ...` | every column it went over was shown, but the sweep stopped short (see `DEG`): swing further |
| `TIMED  3.0 S  71/71 COLS  TAKE 3` | a timed take |
| `HOLD STILL - GYRO NOT ZEROED` | the bar never stayed steady for 0.6 s within 3 s of the countdown. Serial: `[lab-brush] bias not captured: spread ... drift ...` |
| `NO SWEEP - BACK TO SETUP` | ready, but nothing faster than 20 degrees per second within 15 s |
| `NOT HELD STILL - BACK TO SETUP` | gyro pace, after a take: never steady for a second within 15 s |
| `MOTION SENSOR STOPPED - TRY AGAIN` | no gyro reading for half a second; see `[lab-imu]` on serial |

Footer notes: `NOT SAVED - STORAGE ERROR` and `KEYBOARD FAILED` (red), `EMPTY
TEXT - KEPT THE OLD ONE` (dim).

`TAKE n` counts takes since the mode opened. Serial prints one line per take,
nothing while painting:
`[lab-brush] take 3: GOOD 1560 ms 58 deg 58/58 cols dir +1 lat 30 flush 3400 us imu 108 Hz`.
`lat` matches each photo to its Latency setting; `flush` is the slowest slit
redraw (over 16.7 ms it sets the real column rate); `imu` is the sample rate
the loop achieved.

## First session (nothing here has been tried yet)

Do Lab > Motion check first (see `docs/lab-modes.md`): `GYRO OK`, and the dot
rolls to the low end.

1. **Test card, Timed.** No gyro involved, so this checks the display side
   alone. In the photo:
   - the **yellow block must be at the photo's left**. If it is at the right,
     turn on Options > Mirror.
   - the **red line must be on top**. If it is at the bottom, turn on Options >
     Flip top end. (Wrong only some of the time: the bar was not upright when
     the countdown ended; the threshold is `kUprightMinG`.)
   - the white ticks (every 10th column) should be evenly spaced if your speed
     was even; the dotted green line shows single columns; the 7 rows show as
     separate dots (`kRowGapPx`).
   - too dim or too thin: Slit: Wide.
2. **Test card, Gyro**, sweeping both ways, with Mirror as step 1 left it.
   The yellow block must stay at the left both times.
   - At the **right both times**, while step 1 came out right:
     `kCameraYawSign` is wrong. Change it to -1. (Mirror would also flip
     both gyro photos, but it would then mirror the timed ones, so fix the
     sign.)
   - It **changes side with the direction**: the column order is not being
     applied per pass. That is a bug, not the sign; note the `dir` in the
     serial lines and report it.
3. **Latency.** Text in Gyro pace, a fast sweep and a slow one, for each of
   Options > Latency 0, 15, 30, 45, 60 ms. Keep the value where letters do not
   lean or smear with speed (match photos by `lat` in the serial line), and
   set it as `kLatencyDefaultIndex`.
4. **Backlight edges.** Look at the first columns of a gyro take: dim or
   missing ones mean the backlight comes up too late from 1%. Set
   `kDarkBacklightPercent` higher (100 disables the dark backlight).
5. `HOLD STILL` on a hand-held bar: the stillness limits are estimates. Watch
   the gyro rate in Lab > Motion check while holding the bar the way you paint,
   and set `kBiasMaxSpreadDps` above the swing you see.

## Tuning

All in `src/lab/lightbrush/core/LightBrushTuning.h`, section "TUNE ON
HARDWARE", in this order.

| Constant | Value | What it changes |
|---|---|---|
| `kLatencyStepsMs`, `kLatencyDefaultIndex` | 0/15/30/45/60, 2 (30 ms) | the lead (`rate x latency`); picked on the device in Options |
| `kColumnPitchDeg`, `kWidePitchDeg` | 1.0, 1.5 | degrees of swing per column (1.0: square cells at about 0.57 m) |
| `kCameraYawSign` | +1 (estimate) | the yaw sign of a camera-left to camera-right sweep |
| `kDarkBacklightPercent` | 1 | backlight while armed and dark; 100 disables it |
| `kRowGapPx` | 6 | dark pixels between the 7 rows along the bar |
| `kBiasMaxSpreadDps`, `kBiasMaxDriftDps` | 6, 1 | steady enough to zero the gyro: per-axis swing, and drift between the window halves |
| `kStartRateDps`, `kStartHoldMs` | 20, 50 | the start of a sweep (and its direction) |
| `kMinPaintRateDps` | 6 | below this the slit is black |
| `kStallRateDps`, `kStallMs`, `kStallMinProgress` | 5, 600, 0.30 | a stopped sweep ends the take; before 30% it is a false start |
| `kSlitThinPx`, `kSlitMidPx` | 16, 48 | slit widths |
| `kUprightMinG` | 0.5 | how upright the bar must be to decide which end is up |

Design limits below that section: `kMaxTextChars` 15 (89 columns),
`kMaxStripColumns` 120, `kSweepDegMin`/`kSweepDegMax` 20/90, `kMaxColumnsPerSec`
60, `kTimedMs` 3000, `kTimedLeadInMs` 500, `kTimedBacklightLeadMs` 50,
`kArmTimeoutMs` 15000,
`kRearmStillMs` 1000, `kTimedMaxPasses` 10, `kGripInsetPx` 120.

## How it works

- The UI stays in the reader's landscape orientation; image rows run along the
  long side and the slit is a band across the short side, centred on y 86. One
  column is one `DisplayManager::flushColumnsDirect` call of 640 x 16 pixels.
  The backlight changes only on phase and state edges, never per column.
- Gyro pace: `yawRate = dot(gyro - bias, gravityUnit)`, the turn about the
  vertical, whatever the chip's mounting. It is integrated with the real time
  between samples. The pass direction is the sign of the 50 ms start; only
  motion that way paints. The column order is set once when painting starts:
  `columnsReversed(direction, Mirror)`.
- The swing is `columns x pitch`, so letter shape does not depend on text
  length. The column comes from the swept angle through an arc correction
  (`core/ArcMap.h`): the camera sees the swing side-on, so columns follow the
  sine of the angle and come out even in the photo.
- Columns are never queued: whatever column the angle is on when a redraw is
  due (`core/ColumnPacer.h`, `redrawDue`) is drawn; a sweep that is too fast
  skips columns rather than lagging. The display caps a take at 60 columns per
  second, so a 2-4 s sweep holds at most about 120 columns; sideways
  resolution, not rows, is the limit.

Preference keys: `lb_text`, `lb_src`, `lb_pace`, `lb_lat`, `lb_color`,
`lb_slit`, `lb_wide`, `lb_mirror`, `lb_flip`. It also reads `lab_xflip`.

Files, all under `src/lab/lightbrush/`: `LightBrushMode.cpp` (the phase
machine), `LightBrushScreen.*` (Setup and Options), `LightBrushSlit.h` (slit,
pacing, backlight, countdown), `LightBrushMotion.h` (IMU side),
`LightBrushSettings.*` (preferences), `core/` (all the logic, Arduino-free).
Host tests: `test/test_lab_lightbrush` (`pio test -e native_test`); set
`LAB_ARTIFACT_DIR` to get `lightbrush_source.ppm`, `lightbrush_exposure.ppm`
and `lightbrush_exposure_back.ppm`, the simulated photos of an uneven sweep
in each direction.

Not built: image (BMP) import, upload page (after the first camera session),
painting on the return swing.
