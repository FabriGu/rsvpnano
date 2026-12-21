# Rainstick

Lab > Rainstick. Tip one end of the bar down and 2,400 grains pour the full
640 px through a field of pegs. Every peg hit is synthesised live on the
speaker, pitched by where it happens along the bar: a slight tilt is a few
separate chimes, a steep tilt is a downpour. Struck pegs glow in ink and fade
with the sound. A finger held on the glass is a dam, a tap plucks a peg, a
shake scatters the sand with a rumble. With the timer on, the bar becomes a
sand timer: stand it on end and a 5, 10 or 25 minute pentatonic patter runs,
and you turn it over to go again.

**Status:** built, compiles for rev1 and rev2, host-tested. **Never run on
hardware.** Do the [first-flash checklist](#first-flash-checklist) before
trusting any number below.

Framework contract and shared helpers: [../lab-modes.md](../lab-modes.md).
Look and feel: [../lab-style.md](../lab-style.md).

## Controls

On the tube (immersive: no header or footer bands):

| Input | What it does |
|---|---|
| Tilt along the bar | Pours. Below about 7 degrees (0.12 g) nothing moves. |
| Touch held still (12 px or less) for 150 ms | A dam: a 16-cell (32 px) disc that sand cannot enter. Sand already under the finger runs out. Drag to move it; lift to remove it. A swipe never becomes a dam. |
| Tap | Plucks the peg under the finger: one note in the current sound and the nearest peg glows. Nothing is stored and there is no rest gate. |
| Vertical swipe | Opens the options list. |
| Shake | Throws every grain up to 36 cells in a random direction, over other sand, plays thunder and tints the background for one frame. |
| BOOT tap / PWR tap / BOOT hold | Lab list / main menu / standby (the Lab defaults; the tube consumes no button). |

The options list (a standard `lab::ListMenu`, drawn by `renderMenu`):

| Row | A deliberate tap does |
|---|---|
| `Sound: Chimes` / `Rain` / `Seeds` | Next material, saved in `rs_mat`, then a 4-note preview in the new voice (x cells 40, 120, 200, 280, 70 ms apart). |
| `Timer: Off` / `5M` / `10M` / `25M` | Next duration, saved in `rs_timer`, and one tick note. |
| `Back` | Back to the tube. |

A vertical swipe moves one row (with a soft tick note). BOOT also goes back to
the tube. The list opens on Sound. While it is open the sand does not step;
audio keeps its heartbeat. Leaving the list after the Timer value changed
starts a fresh pile (with the neck when the timer is on). Every switch between
tube and list resets the 300 ms tap guard and repaints the whole screen.

Pour direction is set once for every mode in Lab > Motion check (pref
`lab_xflip`); volume is the Lab > Volume row.

The device stays awake while the timer runs on the tube (in the options list
the timer is frozen and does not count). Otherwise it stays awake for 60 s
after the last touch or the last change of tilt greater than 0.05 g; moving
sand and a constant sensor offset do not count, so a bar left on a table goes
to standby as usual.

## Sand timer

With Timer set, a wall (the neck) closes column 160, mid-bar, and the sand
starts packed in the left half. Stand the bar on end, left end up:

- Past 0.45 g (about 27 degrees, where every grain is loose) the timer runs.
  It lets exactly one grain through the neck every duration / 2400 ms: 125 ms
  for 5M, 250 ms for 10M, 625 ms for 25M. The grain nearest the middle row
  goes through, lands loose on the other side and rains down through the pegs.
- Flatter than 0.45 g it pauses; tip it again to continue.
- When the top side is empty it is done, even if the bar was laid down right
  after the last grain: TIME UP, an ascending run of 8 notes
  played twice, and one tinted frame. Turn the bar over (the other side is now
  on top) and it runs again the other way.
- A stall (a slow frame) lets at most 4 grains through at once; the rest of the
  backlog is dropped, not owed. The time spent in the options list is not
  counted.
- Expect it to run a little long: the first grains need about 1.5 s to reach
  the neck. On the host a 60 s timer finishes in 61.4 s.

Footer text for the timer (the countdown is M:SS, from what is still on top):

| State | Footer |
|---|---|
| Idle (never run) | left dim `STAND ON END TO START`, right dim the full duration (`5:00`) |
| Idle, stood on end with the sand end down | left dim `TURN IT OVER TO START`, right dim the full duration |
| Running | right dim the countdown |
| Paused | left dim `PAUSED - TIP TO RUN`, right dim the countdown |
| Done | centred ink note `TIME UP - FLIP TO GO AGAIN` until the next run or 60 s |

`SandTimer` (`core/SandTimer.{h,cpp}`) is pure: the tube feeds it the smoothed
tilt and the count of grains left of the neck, and moves the grains it asks for
with `SandSim::meterNeck()`.

## Footer text and problems

The tube draws no header or footer band. Its text sits in small boxes in the
footer slot (rows 147 to 166, the text plus 4 px each side) over the sand, so
the rest of the tube stays continuous. By priority (problem, then timer, then
hint):

| On screen | Meaning |
|---|---|
| `TILT TO POUR - SWIPE FOR OPTIONS` (left, dim) | The hint on entry; it goes at the first moved grain or after 3 s. |
| `NO SPEAKER - WATCH THE SAND` (centred, accent) | The audio stream did not start; the mode runs silent. Centred for 2.5 s on entry, then at the footer left whenever the hint, timer prompt or another note is not using it, and always on the options list. See `[lab-audio]`. |
| `NO MOTION SENSOR - SAND PAUSED` (left, accent) | No new sample for 0.5 s. The sand is held level rather than pouring on a stale reading; the text clears when samples return. |
| `SOUND NOT SAVED` / `TIMER NOT SAVED` (accent) | The value changed but the pref write failed. |

Fatal screens use the notice layout; tap or BOOT goes to the Lab list, and
nothing leaves by itself:

| Headline (accent) | Detail | Meaning |
|---|---|---|
| `NO MOTION SENSOR` | `NOTHING TO POUR WITH` | No motion sensor answered on entry. See `[lab-imu]` on serial. |
| `OUT OF MEMORY` | `THE SAND NEEDS 42 KB OF RAM` | The internal RAM for the grid and grains could not be allocated. Serial prints the largest free block. |

Both end with the action `BOOT FOR LAB LIST`.

## Files

| File | Role |
|---|---|
| `src/lab/rainstick/RainstickMode.cpp` | The mode: screens (tube, options, fatal), prefs, audio start/stop, note runs. |
| `src/lab/rainstick/Tube.{h,cpp}` | The tube screen: IMU, touch (dam, pluck, swipe), stepping, timer metering, frames, diagnostics. |
| `src/lab/rainstick/TubeOverlay.{h,cpp}` | The tube's look: the palette from the theme, the footer text boxes, the column flush. |
| `src/lab/rainstick/RainstickOptions.{h,cpp}` | The options list. |
| `src/lab/rainstick/core/RainstickTuning.h` | Every knob (see below). |
| `src/lab/rainstick/core/SandSim.{h,cpp}` | The sand: grid, pegs, peg glow, neck, grains, step, scatter, dam, impacts. |
| `src/lab/rainstick/core/SandRaster.{h,cpp}` | One screen column from the grid (the `flushColumnsDirect` callback body). |
| `src/lab/rainstick/core/SandTimer.{h,cpp}` | The sand timer state machine. |
| `src/lab/rainstick/core/RainSynth.{h,cpp}` | The sound: impact ring, 10 voices, materials, noise bed, thunder, soft clip. |
| `src/lab/rainstick/core/NoteRun.h` | The scheduled note runs (TIME UP, material preview). |
| `src/lab/rainstick/core/Impact.h` | The one struct the sand and the synth share. |
| `test/test_lab_rainstick/` | Host tests for all of `core/`. |

Everything under `core/` is Arduino-free, uses single precision only and
allocates nothing: the mode lends the simulation its two heap blocks in
`enter()` and frees them in `exit()`.

## How it works

- **Model.** A top view of the tube, 320 x 86 cells of 2 px, one byte per cell.
  Only the long axis drives it (`lab::longAxisG`), so the short-axis sign of
  the IMU never matters. The tilt is low-passed (80 ms) inside the simulation.
- **Letting go.** Each grain has its own threshold between 0.12 g and 0.42 g.
  It rolls when the tilt is above it and rests again 0.03 g below it. Slight
  tilt = few loose grains = separate notes; from about 0.45 g everything moves.
- **Trickle.** Face erosion: a resting grain with open space downhill is
  knocked loose with a small chance per step that grows linearly from zero at
  `kRestG` (`kErodeProbFullG`), and then rolls until resting sand or the tube
  end stops it. Lane drift: a rolling grain now and then steps diagonally
  (`kLaneDriftPer128`), because pegs sit on every third row only and a grain
  bumped off one would otherwise glide the rest of the bar in silence.
- **Dead zone.** Below `kRestG` nothing is loose and nothing erodes, whatever
  its history. This floor keeps an accelerometer offset from making sand creep.
- **Shake.** Each grain is thrown along one of eight directions to the
  farthest free cell within a random reach of up to `kScatterCells`. It flies
  over other grains; a wall, a peg, the neck, the tube end or the dam stops it.
- **Dam.** Nothing moves into the disc. A grain under it when the finger comes
  down keeps moving until it is out, and then cannot come back.
- **Impacts.** A grain that has run at least 3 cells and meets a peg reports a
  `Peg` impact and lights that peg; one that has run at least 8 and is stopped
  by the tube end, the neck or resting sand reports a `Pile` impact (no glow).
  The neck is never struck as a peg. At most 24 impacts per step go to the
  synth; the rest only raise the noise bed.
- **Sound.** The main loop pushes impacts into a 64-slot lock-free ring; the
  audio task (core 0) pops them and never reads the simulation. Each 15 ms
  block takes half of what is waiting (at most 16), and the material starts at
  most its own cap of voices (CHIMES 3, RAIN 16, SEEDS 8), spread across the
  block; the rest of what it took joins the noise bed. A new voice takes a free
  one, else the quietest (smallest `|y1| + |y2|`).
- **Level.** The output is `0.45 * x / (1 + |x|)` of full scale: it cannot reach
  0.45 for any input. A gentle hit (energy 0) peaks at about 0.12 FS, about
  9 dB above the previous build. The DAC runs at the Lab volume (0 dB by
  default), not the +32 dB the reader's beep uses.
- **Picture.** Every 33 ms, and only if something changed (moved sand, a
  glowing peg, new text), the tube calls `flushColumnsDirect`; each column
  comes straight from the grid, and the canvas is read only inside the text
  boxes. Colours come from the theme every frame, so the night theme stays
  amber: walls dim; pegs dim at mid alpha, below the grains; a struck peg ink,
  then strong, then mid, with a one-tier-dimmer plus around it at the top two
  tiers; resting grains ink at alpha 220/180/150, moving grains full ink; the
  dam dim at faint alpha. Red is used only for problem text.

## Constants to tune

Every knob is in `src/lab/rainstick/core/RainstickTuning.h`. Geometry (grid,
pegs, neck column, cell bits) stays in `SandSim.h`; the ring size and the
0.45 ceiling `kOutputPeak` stay in `RainSynth.h`; the materials table is in
`RainSynth.cpp`.

| Constant | Value | Raise it to... |
|---|---|---|
| `kRestG` | 0.12 g | stop sand creeping on a flat table (the first knob to try) |
| `kFullG`, `kThresholdSpread` | 0.50 g, 0.8 | need a steeper tilt before everything pours |
| `kRestHysteresisG` | 0.03 g | make a started trickle harder to stop |
| `kGravityTauMs` | 80 ms | smooth a jittery pour (adds lag) |
| `kMaxInputG` | 1.5 g | let a harder knock through the tilt clamp |
| `kMoveProbMin` / `kMoveProbMax` / `kMoveProbFullG` | 0.45 / 1.0 / 0.8 g | change grain speed at slight / steep tilt |
| `kErodeProbFullG` | 0.0005 per step | get a busier trickle at slight tilt (0 = off) |
| `kLaneDriftPer128` | 8 (1 step in 16) | get more peg hits out of each grain |
| `kMinRunCells`, `kPileRunCells` | 3, 8 | get fewer peg / landing sounds |
| `kImpactEnergyBase`, `kImpactEnergyPerRunCell` | 48, 6 | make short runs louder / longer runs louder |
| `kMaxImpactsPerStep` | 24 | send more impacts to the voices instead of the noise bed |
| `kScatterCells` | 36 | throw sand further on a shake (the spec's 6 is superseded, see notes) |
| `kDamRadiusCells` | 16 (32 px) | widen the finger (the spec's 7 is superseded) |
| `kShake` | 0.9 g, 3 crossings, 40-200 ms gaps, 600 ms window, 1200 ms refractory | make a shake harder to trigger (framework defaults) |
| `kVoiceMixGain` | 0.7 | make one hit louder against the ceiling (was 0.4) |
| `kMinImpactAmp` | 0.5 | make the gentlest hit louder (was 0.25) |
| `kPilePitchRatio`, `kPileGain` | 0.5, 0.6 | landing sound: an octave down, softer |
| `kMaxTriggersPerBlock` | 16 | take more impacts per 15 ms block (each material has its own lower cap) |
| `kBedGainCap`, `kBedAttackMs`, `kBedReleaseMs`, `kBedFullOverflowPerBlock` | 0.15, 10 ms, 180 ms, 40 | the downpour hiss |
| `kBedHighPassHz`, `kBedMakeupGain` | 2500 Hz, 2.0 | the hiss colour and level |
| `kThunderMs`, `kThunderHz`, `kThunderBandwidthHz`, `kThunderAttackMs`, `kThunderGain` | 350 ms, 500 Hz, 150 Hz, 15 ms, 0.9 | the shake rumble |
| `kTimerTipG` | 0.45 g | need a steeper stand before the timer runs |
| `kTimerMaxMeters` | 4 | catch up more grains after a stall |
| `kTimerDurationsMs` | 0, 5, 10, 25 min | the timer choices (keep them multiples of 2400 ms) |
| `kFrameIntervalMs` | 33 ms | frame pacing |
| `kKeepAwakeMs`, `kKeepAwakeTiltDeltaG` | 60 s, 0.05 g | standby hold-off when the timer is not running |
| `kDamArmMs`, `kDamStillPx` | 150 ms, 12 px | when a held touch becomes a dam |
| `kImuStaleMs` | 500 ms | when a silent IMU pauses the sand |
| `kHintMs`, `kDoneNoteMs` | 3 s, 60 s | how long the hint and TIME UP stay |
| `kPluckEnergy`, `kMenuTick`, `kTimerTick`, `kDoneRun`, `kPreviewRun` | 160; 64; 200; 8 notes x 2 at 90 ms; 4 notes at 70 ms | the notes the mode plays itself |

Materials (`kMaterials` in `RainSynth.cpp`):

| Material | Voicing | Range | Decay (60 dB) | Voices per block | Peg glow fade per frame |
|---|---|---|---|---|---|
| CHIMES | Scale: C6 to E7 pentatonic by position | `kPentatonicHz` | 90 ms | 3 | 85 (about 3 frames) |
| RAIN | Noise burst, random centre | 2000-5500 Hz | 9 ms | 16 | 255 (one frame) |
| SEEDS | Swept by position, +/- 8 % | 700-1800 Hz | 14 ms | 8 | 255 (one frame) |

## Serial

One line every 5 s while the tube is open, and nothing else unless something
fails. The format (made-up numbers; nothing has been measured yet):

```
[rainstick] frame=24 ms steps=450 imu=118 Hz impacts=312
```

`frame` is the slowest screen flush in the window, `steps` the simulation
steps run (450 is the full 90 per second), `imu` the delivered sample rate,
`impacts` every collision including those over the per-step cap.

## Host tests

```
cd <repo root>
PLATFORMIO_CORE_DIR=/Users/fabrizioguccione/Projects/rsvpnano-wt/.platformio-core \
  /opt/homebrew/bin/pio test -e native_test -f test_lab_rainstick
```

- `test_sand.cpp`: conservation and exclusion over a 5000-step tilt / shake /
  dam trace, stillness at 0.10 g, the hysteresis ramp, pours both ways, slight
  tilt playing the length of the bar for 40 s, the peg-hit ramp from 0.15 to
  0.30 g, the dam, the shake, determinism, the step clock, the raster (walls,
  pegs, glow tiers and bloom, moving grains), one glow slot per peg, a Peg
  impact lighting exactly its peg (Pile impacts light nothing, glow decays to
  0), the layout without the neck unchanged (golden checksum), neck
  conservation and exclusion (no grain ever in column 160, no Peg impact at
  the neck), and a 60 s timer draining at 1 g within 63 s with done once,
  then turned over, refilling and done again.
- `test_timer.cpp`: the `SandTimer` states (Idle, Running, Paused, Running,
  Done, turned over), one meter per interval, the 4-meter catch-up cap,
  `remainingMs`, and the TIME UP / preview note runs.
- `test_synth.cpp`: the 0.45 full-scale limit (also in the worst case),
  audibility, silence within 400 ms, the chime scale, the noise bed, thunder,
  a gentle energy-0 CHIMES hit at 0.10 FS or more, CHIMES starting at most 3
  voices per block with the excess raising the bed, and a steal taking the
  quietest voice.

Measurements are printed as test messages, among them `gentle-hit peak FS`
(0.116) and `timer drain seconds` (61.4 both ways).

To hear and see it on the Mac, set `LAB_ARTIFACT_DIR` to an existing folder:

```
mkdir -p /tmp/rainstick
LAB_ARTIFACT_DIR=/tmp/rainstick PLATFORMIO_CORE_DIR=... pio test -e native_test -f test_lab_rainstick
afplay /tmp/rainstick/rainstick.wav
```

`rainstick.wav` is 42 s: for each material in turn, a slight tilt, a steep
pour past a finger dam, a shake, and the pour back. `rainstick_00.ppm` to
`rainstick_09.ppm` are ten frames of the first of those (Preview opens them).

## First-flash checklist

Do Lab > Motion check first (see [../lab-modes.md](../lab-modes.md)), then:

1. **Speaker fitted.** Confirm a speaker is plugged into the MX1.25 header.
   Lab > Volume plays a tone; in Rainstick there is no `NO SPEAKER` note.
2. **Loudness A/B.** Compare a slight-tilt trickle against the focus-timer
   beep. If the trickle is still more than about 20 dB quieter, file a
   foundation change for Lab DAC levels of +12 / +18 dB (`lab::audio`,
   shared by every mode; not changed here). A steep pour must not rattle or
   crackle: if it does, lower the Lab volume, then `kOutputPeak`.
3. **Tilt range in the hand.** Hold the bar and retune `kThresholdSpread` /
   `kFullG` so 10 to 17 degrees covers trickle to pour. (On the host: about
   3 peg hits a second at 0.15 g, 17 at 0.18 g, 45 at 0.21 g, 285 at 0.24 g.)
4. **Standing on end.** Standing the bar on its end (timer on) must not rotate
   the screen.
5. **Timer accuracy.** Stopwatch the 5M timer: TIME UP within 5 s of 5:00.
6. **Frame time.** Note `frame=` on serial during a steep pour with lit pegs
   and a text box up. Under about 30 ms is the plan; if it is much more the
   sand still runs at full speed (`steps=` stays near 450) but the picture
   gets choppy: raise `kFrameIntervalMs`.
7. **Direction.** Sand runs to the **low** end. If it climbs, go to
   Lab > Motion check and tap once (stores `lab_xflip`), in both handedness
   settings.
8. **Picture.** Sand is upright and not mirrored, pegs are a regular dim field
   below the grains, struck pegs light up, the footer boxes read normally. If
   the image is mirrored, the mapping is in `DisplayManager::flushColumnsDirect`
   (foundation), not here.
9. **Flat table.** Lay the bar down after a pour (timer off). All sand must
   stop within a second and the screen must go to standby on the usual timer.
   If sand creeps, raise `kRestG` (0.02 g at a time). If it never sleeps,
   raise `kKeepAwakeTiltDeltaG`.
10. **Shake.** A firm shake scatters, rumbles and flashes; setting the bar
    down or turning it over does not. Tune `kShake` against the HP bar in
    Motion check.
11. **Touch.** A resting finger becomes a dam after a moment and sand flows
    around it; a quick tap plucks one note and lights a peg; a vertical swipe
    opens the list and never leaves a dam behind.
12. **Leaving.** BOOT, PWR, BOOT hold and the idle timer all stop the sound at
    once, and re-entering works every time (serial shows `[lab] close
    rainstick` and no `[lab-audio] stop timed out`).

## Notes for whoever tunes it

- `decayMs` is a 60 dB time, not a time constant. A voice is then freed, which
  is why silence is exactly zero a moment after the sand stops.
- A grain stops being loose at `max(threshold - kRestHysteresisG, kRestG)`.
  Without the floor, about 3 % of the sand would still be rolling at 0.10 g
  after any pour: the flat-table creep the dead zone exists to prevent.
- Superseded spec items, all found in review on the host: face erosion and
  lane drift (the spec's fixed thresholds alone jam the pile below about
  0.22 g and pour everything above 0.24 g); the shake as a throw of up to 36
  cells (`kScatterCells` 36 against the spec's 6-cell random walk, which moved
  5 % of a packed pile); the dam radius 16 against the spec's 7; tap at rest
  to change material (now a tap plucks, and Sound is in the options list);
  the oldest voice stolen (now the quietest); the one-frame red grain flash
  (now struck pegs glow in ink). None has been seen on hardware.
- Between about 0.21 and 0.24 g the pour still steepens quickly (about six
  times the peg hits): that is where enough grains are loose by threshold to
  form a connected path out of the pile. `kThresholdSpread` and `kFullG`
  move it.
- Sound follows the motion by about 100 ms (tilt filter, frame flush, audio
  buffering). It is a rainstick, not an instrument to play in time.
- Not done, on purpose: a standby face, daily peg seeds, a web port, endless
  wrap (the timer covers the ambient use), an animated shake throw, a capsule
  dam, Lab DAC levels above +6 dB (foundation, checklist item 2) and a split
  of `SandSim::step` (no golden checksum guards a mid-pour refactor yet).
- AVOID reading simulation state from the synth or adding I2C calls to
  `RainSynth::render`: it runs on the audio task on the other core.
