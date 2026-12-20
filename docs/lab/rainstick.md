# Rainstick

Lab > Rainstick. Tip one end of the bar down and 2,400 grains pour the full
640 px through a field of pegs. Every peg hit is synthesised live on the
speaker: a slight tilt is a few separate chimes, a steep tilt is a downpour.
A finger on the glass is a dam; a shake scatters the sand with a rumble.

**Status:** built, compiles for rev1 and rev2, host-tested. **Never run on
hardware.** Do the [first-flash checklist](#first-flash-checklist) before
trusting any number below.

Framework contract and shared helpers: [../lab-modes.md](../lab-modes.md).

## Controls

| Input | What it does |
|---|---|
| Tilt along the bar | Pours. Below about 7 degrees (0.12 g) nothing moves. |
| Shake | Throws every grain up to 36 cells in a random direction, over other sand, and plays thunder. |
| Finger held over 0.3 s, or dragged over 20 px | A dam (7-cell disc) that sand cannot enter. Sand already under the finger runs out. It follows the finger and goes when you lift. |
| Quick tap, sand at rest for 0.5 s | Next material: CHIMES, RAIN, SEEDS. Saved in pref `rs_mat`. |
| Tap while sand moves, edge swipes | Ignored. |
| BOOT tap / PWR tap / BOOT hold | Lab list / main menu / standby (the Lab defaults; the mode consumes no button). |

There are no hold gestures. Pour direction is set once for every mode in
Lab > Motion check (pref `lab_xflip`); volume is the Lab > Volume row.

The device stays awake for 60 s after the last touch or the last change of
tilt greater than 0.05 g. Moving sand and a constant sensor offset do not
count, so a bar left on a table goes to standby as usual.

## What you may see instead of sand

| On screen | Meaning |
|---|---|
| `IMU UNAVAILABLE - BOOT TO EXIT` | No motion sensor answered on entry. Nothing else runs. See `[lab-imu]` on serial. |
| `OUT OF MEMORY` (2 s, then back to the Lab list) | The 42 KB of internal RAM for the grid and grains could not be allocated. Serial prints the largest free block. |
| `NO SOUND - SPEAKER UNAVAILABLE` (3 s banner) | The audio stream did not start; the mode runs silent. See `[lab-audio]`. |
| `IMU READ FAIL - SAND PAUSED` (banner while it lasts) | No new sample for 0.5 s. The sand is held level rather than pouring on a stale reading; it resumes by itself. |
| `<MATERIAL> - NOT SAVED` | The material changed but `rs_mat` could not be written. |
| `TILT TO POUR` | The hint, once per visit after 2 s of rest. |

## Files

| File | Role |
|---|---|
| `src/lab/rainstick/RainstickMode.cpp` | The mode: IMU, touch, audio start/stop, frame pacing, overlay, errors. |
| `src/lab/rainstick/core/SandSim.{h,cpp}` | The sand: grid, pegs, grains, step, scatter, dam, impacts. |
| `src/lab/rainstick/core/SandRaster.{h,cpp}` | One screen column from the grid (the `flushColumnsDirect` callback body). |
| `src/lab/rainstick/core/RainSynth.{h,cpp}` | The sound: impact ring, 10 voices, materials, noise bed, thunder, limiter. |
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
- **Trickle.** A loose grain buried behind resting ones cannot leave, so
  thresholds alone give a dozen notes and then silence at a slight tilt.
  Two small rules fix that. Face erosion: a resting grain with open space
  downhill is knocked loose with a small chance per step that grows linearly
  from zero at `kRestG` (`kErodeProbFullG`), and then rolls until resting sand
  or the tube end stops it, so the pile keeps giving grains up for as long as
  the bar is held. Lane drift: a rolling grain now and then steps diagonally
  (`kLaneDriftPer128`), because pegs sit on every third row only and a grain
  bumped off one would otherwise glide the rest of the bar in silence.
- **Dead zone.** Below `kRestG` nothing is loose and nothing erodes, whatever
  its history. This floor is what keeps an accelerometer offset from making
  sand creep.
- **Shake.** Each grain is thrown along one of eight directions to the
  farthest free cell within a random reach of up to `kScatterCells`. It flies
  over other grains; a wall, a peg, the tube end or the dam stops it.
- **Dam.** Nothing moves into the disc. A grain that is under it when the
  finger comes down keeps moving until it is out, and then cannot come back.
- **Impacts.** A grain that has run at least 3 cells and meets a peg reports a
  `Peg` impact; one that has run at least 8 and is stopped by the tube end or
  by resting sand reports a `Pile` impact. At most 24 per step go to the
  synth; the rest only raise the noise bed.
- **Sound.** The main loop pushes impacts into a 64-slot lock-free ring; the
  audio task (core 0) pops them. It never reads the simulation and never
  touches I2C. Each block plays half of what is waiting (at most 16), spread
  across the block, so the bursts the main loop delivers after each screen
  flush come out as a patter.
- **Level.** The output is `0.45 * x / (1 + |x|)` of full scale: it cannot reach
  0.45 for any input. The DAC runs at the Lab volume (0 dB by default), not
  the +32 dB the reader's beep uses.
- **Picture.** Every 33 ms, and only if something changed, the mode calls
  `flushColumnsDirect`; each column comes straight from the grid. The only
  frame-buffer read is canvas rows 4 to 22 while a text banner is up. Colours
  are theme colours, so the night theme stays amber.

## Constants to tune

Simulation, `src/lab/rainstick/core/SandSim.h`:

| Constant | Value | Raise it to... |
|---|---|---|
| `kRestG` | 0.12 g | stop sand creeping on a flat table (the first knob to try) |
| `kFullG`, `kThresholdSpread` | 0.50 g, 0.8 | need a steeper tilt before everything pours |
| `kRestHysteresisG` | 0.03 g | make a started trickle harder to stop |
| `kGravityTauMs` | 80 ms | smooth a jittery pour (adds lag) |
| `kMoveProbMin` / `kMoveProbMax` / `kMoveProbFullG` | 0.45 / 1.0 / 0.8 g | change grain speed at slight / steep tilt |
| `kErodeProbFullG` | 0.0005 per step | get a busier trickle at slight tilt (lower it for sparser notes, 0 = off) |
| `kLaneDriftPer128` | 8 (1 step in 16) | get more peg hits out of each grain |
| `kMinRunCells`, `kPileRunCells` | 3, 8 | get fewer peg / landing sounds |
| `kMaxImpactsPerStep` | 24 | send more impacts to the voices instead of the noise bed |
| `kPegSpacingX`, `kPegSpacingY` | 8, 6 cells | thin the peg field |
| `kGrainCount` | 2400 | more sand (6 bytes each) |
| `kScatterCells`, `kDamRadiusCells` | 36, 7 | bigger shake, wider finger |
| `kSimHz`, `kMaxStepsPerFrame` | 90, 6 | faster sand / more catch-up after a slow frame |

Sound, `src/lab/rainstick/core/RainSynth.h` and the `kMaterials` table in
`RainSynth.cpp`:

| Constant | Value | Meaning |
|---|---|---|
| `kMaterials[]` | CHIMES 1046-2637 Hz, 90 ms; RAIN 2000-5500 Hz, 9 ms; SEEDS 700-1800 Hz, 14 ms | `decayMs` is the time to fall 60 dB; the voice is then freed |
| `kPentatonicHz` | C6 to E7 | the chime scale, picked by position along the bar |
| `kOutputPeak` | 0.45 | ceiling as a fraction of full scale; lower it if the speaker rattles |
| `kVoiceMixGain` | 0.4 | loudness of one hit against the ceiling |
| `kMinImpactAmp` | 0.25 | loudness of the gentlest hit |
| `kPilePitchRatio`, `kPileGain` | 0.5, 0.6 | landing sound: an octave down, softer |
| `kMaxTriggersPerBlock` | 16 | voices started per 15 ms block |
| `kBedGainCap`, `kBedAttackMs`, `kBedReleaseMs` | 0.15, 10 ms, 180 ms | the downpour hiss |
| `kThunderMs`, `kThunderHz`, `kThunderGain` | 350 ms, 500 Hz, 0.9 | the shake rumble |

Mode, top of `src/lab/rainstick/RainstickMode.cpp`:

| Constant | Value | Meaning |
|---|---|---|
| `kFrameIntervalMs` | 33 | frame pacing |
| `kShakePeakG` and the other `kShake*` | 0.9 g, 3 crossings, 40-200 ms gaps, 600 ms window, 1200 ms refractory | what counts as a shake |
| `kDamHoldMs`, `kDamMovePx` | 300 ms, 20 px | when a touch becomes a dam |
| `kTapRestMs` | 500 ms | rest needed before a tap changes material |
| `kKeepAwakeMs`, `kKeepAwakeTiltDeltaG` | 60 s, 0.05 g | standby hold-off |
| `kImuStaleMs` | 500 ms | when a silent IMU pauses the sand |
| `kOverlayMs`, `kHintRestMs` | 1500 ms, 2000 ms | banner timing |

## Serial

One line every 5 s while the mode is open, and nothing else unless something
fails. The format (these numbers are made up, nothing has been measured yet):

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

They check conservation and exclusion over a 5000-step tilt / shake / dam
trace, stillness at 0.10 g, the hysteresis ramp, pours in both directions,
that 0.18 g loosens under a quarter of what 0.45 g does, that 0.18 to 0.22 g
keeps striking pegs in every quarter of the bar for 40 s, that the peg-hit
count ramps from 0.15 to 0.30 g without a jump, that sand under a dam drains,
that one shake moves over a quarter of a packed pile, determinism, the
column raster, and for the synth the 0.45 full-scale limit, audibility,
silence within 400 ms, the chime scale, the noise bed and thunder.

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

1. **Speaker.** A speaker is plugged into the header and the focus-timer beep
   is audible. Lab > Volume plays a tone. In Rainstick, no `NO SOUND` banner.
2. **Direction.** Sand runs to the **low** end. If it climbs, go to
   Lab > Motion check and tap once (stores `lab_xflip`), in both handedness
   settings.
3. **Picture.** Sand is upright and not mirrored, pegs are a regular field,
   the banner text reads normally. If not, the mapping is in
   `DisplayManager::flushColumnsDirect` (foundation), not here.
4. **Frame time.** Read `frame=` from serial during a steep pour. Under about
   30 ms is the plan. If it is much more, the sand still runs at full speed
   (`steps=` stays near 450) but the picture gets choppy: raise
   `kFrameIntervalMs`.
5. **Flat table.** Lay the bar down after a pour. All sand must stop within a
   second and the screen must go to standby on the usual timer. If sand
   creeps, raise `kRestG` (0.02 g at a time). If it never sleeps, raise
   `kKeepAwakeTiltDeltaG`.
6. **Slight tilt.** A few degrees past the dead zone gives separate notes
   that run the length of the bar and keep coming, not a hiss. Too busy:
   lower `kErodeProbFullG`. Too sparse: raise it, or `kLaneDriftPer128`. If it
   jumps straight to a downpour, raise `kThresholdSpread` or `kMinRunCells`.
   (On the host: about 3 peg hits a second at 0.15 g, 17 at 0.18 g, 45 at
   0.21 g, 285 at 0.24 g, averaged over the first 20 s.)
7. **Loudness.** A steep pour must not rattle or crackle. If it does, lower
   the Lab volume, then `kOutputPeak`. If single chimes are too quiet, raise
   `kVoiceMixGain`.
8. **Shake.** A firm shake scatters and rumbles; setting the bar down or
   turning it over does not. Tune `kShakePeakG` against the HP bar in Motion
   check.
9. **Dam.** A resting finger holds sand back and it flows around; lifting
   releases it. A quick tap during a pour does nothing; at rest it changes
   the material and the name appears.
10. **Leaving.** BOOT, PWR, BOOT hold and the idle timer all stop the sound at
    once, and re-entering works every time (serial shows `[lab] close
    rainstick` and no `[lab-audio] stop timed out`).

## Notes for whoever tunes it

- `decayMs` is a 60 dB time, not a time constant. A voice is then freed, which
  is why silence is exactly zero a moment after the sand stops.
- A grain stops being loose at `max(threshold - kRestHysteresisG, kRestG)`.
  Without the floor, about 3 % of the sand would still be rolling at 0.10 g
  after any pour, which is exactly the flat-table creep the dead zone exists
  to prevent.
- Three rules go beyond the original spec, all found in review on the host:
  face erosion and lane drift (the spec's fixed thresholds alone jam the pile
  below about 0.22 g and pour everything above 0.24 g), and the shake as a
  throw of up to 36 cells (the spec's 6-cell random walk through free cells
  moved 5 % of a packed pile). None has been seen on hardware.
- Between about 0.21 and 0.24 g the pour still steepens quickly (about six
  times the peg hits): that is where enough grains are loose by threshold to
  form a connected path out of the pile. `kThresholdSpread` and `kFullG`
  move it.
- Sound follows the motion by about 100 ms (tilt filter, frame flush, audio
  buffering). It is a rainstick, not an instrument to play in time.
- AVOID reading simulation state from the synth or adding I2C calls to
  `RainSynth::render`: it runs on the audio task on the other core.
