# Bar Crawl

Lab > Bar Crawl. A tilt-driven one-line dungeon: the whole 640 px bar is the
dungeon and the joystick. Five short corridors, scored by time, with one dated
run a day seeded from the real-time clock.

**Status:** compiles for both bar-board revisions and passes its host tests.
It has **never run on hardware**; do the tuning pass below on first flash.

Framework contract, shared helpers and the first-flash checklist for the whole
Lab: [../lab-modes.md](../lab-modes.md). Run **Lab > Motion check** first.

## How it plays

| You do | It does |
|---|---|
| Tip the bar | The hero runs downhill. Boulders roll with the same tilt, slower. |
| Tap | Poke: kills walkers within 34 px for 120 ms. The hero keeps moving. A slow tap (down for up to 600 ms without sliding) counts too. |
| Flick the bar up-down | Quake, if the meter is full (7 s): stuns every walker for 2 s and kills those within 90 px. Only motion across the bar counts; an end-to-end shake is steering, not a quake. |
| BOOT tap, during a run | Pause. On the pause screen: tap resumes, BOOT quits to the Lab list. |
| PWR tap, during a run | Nothing, on purpose: a grip cannot quit a run. |
| BOOT hold | Standby, as everywhere (the run is dropped). |

**Keep resting thumbs off the glass.** The panel reports one contact, and a
tap is only seen once the glass is empty, so a thumb lying on the screen makes
every tap invisible (poke, start, resume, run again). The mode cannot see the
second finger, but it can see the first one staying down: after 600 ms the run
footer reads `LIFT THUMB - TAP TO POKE` and the title, pause and result
screens read `LIFT YOUR THUMB OFF THE GLASS, THEN TAP`, until it lifts.

Everything on screen is told apart by shape and height, never by colour alone,
so it reads in the amber night theme:

| Thing | Shape | Rule |
|---|---|---|
| Hero | full-height slab with a 2 px notch | starts at x 56 |
| Boulder | 20 px block floating at mid height | blocks the hero, is pushed at 0.6x, crushes walkers, melts in live lava, vanishes at the exit |
| Walker | half-height saw teeth on the floor (quarter height when stunned) | idles, charges inside 140 px; touching one is death |
| Lava | floor bar: 20% embers (off), 60% flickering (warning), 100% with moving gaps (live) | only live lava kills |
| Collapse | diagonal hatch growing from the left edge | starts after 2.5 s; standing still loses |
| Exit | full-height blinking dashed gate | x 590 |
| Ghost | 2 px outline of a hero | best run of this session on today's corridors |

No lives. Death is a 700 ms burst, the corridor restarts, and 3 s are added.
The score is the total time; the clock stands still during the burst and the
500 ms wipe between corridors.

### Daily loop

- Clock valid: every run uses the day's corridors (seed = local day number x 16
  + corridor index). The first **completed** run of the day is the scored one
  and updates the streak (previous scored day was yesterday: +1, otherwise 1)
  and the all-time best. Later runs that day are practice on the same corridors
  against the session ghost.
- Clock not valid: the title says `DAILY NEEDS CLOCK - LAB > SET CLOCK` and
  only random practice runs are offered. Nothing is scored.
- The local day can move back (the Lab's Time zone row is corrected or changed
  after a flight west; Set clock fixes an RTC that ran ahead). A scored run
  stored up to 2 days ahead of today (`kMaxDaysAhead`, the most a zone change
  can do) still counts: no second scored run until that day has passed, and
  the streak stands. A stored day further ahead is treated as a clock that was
  wrong: the daily is offered and the streak restarts at 1.

## Where things are

| File | What |
|---|---|
| `src/lab/barcrawl/BarCrawlMode.cpp` | the `lab::Mode`: sensor to inputs, screens, preferences, sound |
| `src/lab/barcrawl/BarCrawlView.{h,cpp}` | canvas text screens: title, HUD, footer, pause, result |
| `core/BarCrawlTuning.h` | **every constant**, one place |
| `core/BarCrawlGame.{h,cpp}` | rules, fixed 10 ms step simulation |
| `core/CorridorGen.{h,cpp}` | seeded generator, its fairness rules, lava timing |
| `core/BarCrawlLane.{h,cpp}` | lane drawing, one column at a time (no frame buffer, no heap) |
| `core/BarCrawlDaily.h`, `core/BarCrawlGhost.h` | daily bookkeeping, seeds, session ghost |
| `core/BarCrawlInput.h` | input rules: quake axes, slow-tap poke, resting finger, unattended run |
| `core/BarCrawlBot.h` | scripted player, host tests only |
| `test/test_lab_barcrawl/test_main.cpp` | host self-check |

Everything under `core/` is Arduino-free: fixed arrays (12 entities), no heap,
no `String`.

Screen bands during a run: HUD rows 4-22 (canvas text, flushed only when it
changes), lane rows 40-132 (`flushColumnsDirect` every 33 ms), footer rows
144-164 (quake meter and hints, at most 4 redraws a second).

## Preferences

| Key | Type | Meaning |
|---|---|---|
| `bc_sens` | uchar 0-2 | tilt sensitivity Low / Med (default) / High |
| `bc_day` | int | local day number of the last scored run |
| `bc_day_ms` | uint | its time |
| `bc_streak` | ushort | consecutive scored days ending at `bc_day` |
| `bc_best_ms` | uint | best scored run ever |

It also reads `lab_xflip` (set in Motion check). The ghost is RAM only.

## When something is missing

| Situation | What you see |
|---|---|
| No motion sensor | `NEEDS MOTION SENSOR`; a tap goes back to the Lab list |
| Sensor stops answering (no sample for 500 ms) | title: the ruler is replaced by `NO MOTION DATA`; run: it pauses with `MOTION SENSOR STOPPED ANSWERING` |
| Sensor stops answering on the result screen | a tap goes back to the title, whose ruler reads `NO MOTION DATA` |
| Loop stalled more than 250 ms (battery notice, slow read) | the run pauses itself: `PAUSED ITSELF AFTER A STALL` |
| Bar put down mid-run (tilt unchanged within 0.04 g and no touch for 20 s) | the run pauses itself: `PAUSED ITSELF - THE BAR IS NOT MOVING`; 30 s later the mode stops holding the device awake and the normal standby timer applies |
| Bar moving but nobody playing (no corridor cleared and no touch for 2 min, e.g. in a pocket) | the run pauses itself: `PAUSED ITSELF - NO PROGRESS FOR A WHILE` |
| A finger rests on the glass (down for more than 600 ms) | `LIFT THUMB - TAP TO POKE` in the run footer, `LIFT YOUR THUMB OFF THE GLASS, THEN TAP` elsewhere |
| Touch controller drops out with a finger down (no touch event for 1.5 s) | the contact is forgotten, with a `[lab-barcrawl]` line on the serial log |
| Clock not set / RTC missing | title and result say `DAILY NEEDS CLOCK - LAB > SET CLOCK`; practice only |
| No speaker | title says `NO SPEAKER`; every cue has a visual twin, the game is complete |
| A preference will not save | result: `COULD NOT SAVE THIS RESULT`; title: `COULD NOT SAVE SENSITIVITY` |

## Verify

From the repository root, with the isolated PlatformIO core (never upload or
monitor from this workflow):

```
export PLATFORMIO_CORE_DIR=/Users/fabrizioguccione/Projects/rsvpnano-wt/.platformio-core
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev1
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev2
pio test -e native_test            # or: -f test_lab_barcrawl
```

The host self-check covers: generator rules and determinism for seeds 1-400 x
corridors 0-4; the scripted player finishing all 2000 corridors (within 45 s,
at most 3 deaths, at least 95% deathless) while a careless full-tilt player
dies; the tilt curve and its sign in both landscape orientations; boulder,
lava, walker, collapse, poke and quake rules; suspect freeze and rewind; that
steering (level to full tilt and full-lock reversals in 150-600 ms, with hand
tremor) never raises the shake suspect while a flick across the bar still
fires; the slow-tap and resting-finger rules; the unattended-run pause; the
3 s death penalty; frame clamping and auto-pause; daily bookkeeping, including
a day number that goes back; the ghost; and that no two kinds of thing draw
the same column in a one-colour palette.

## The one on-device tuning pass

Do these in order, once, after Motion check passes. Each step names the
constant in `core/BarCrawlTuning.h`.

1. **Tilt sign, on the title dot.** Open Bar Crawl and tip the bar: the dot on
   the ruler must roll to the low end, in both Handedness settings. If it
   climbs, fix it in **Lab > Motion check** (tap flips `lab_xflip`), not here.
   If the dot is replaced by `NO MOTION DATA`, the sensor is not delivering
   samples: see `[lab-imu]` on the serial log.
2. **Sensitivity.** The outer ruler ticks are full speed for the current
   setting, the inner ticks the dead zone. Swipe up or down to change
   LOW / MED / HIGH. If the hero creeps when the bar lies flat, raise
   `kTiltDeadG` (0.07). If full speed needs an uncomfortable angle on every
   setting, lower `kTiltFullG` ({0.48, 0.38, 0.28}). If he feels laggy or
   jittery, change `kTiltTauMs` (70).
3. **Quake threshold.** Still on the title, flick the bar up-down (across its
   short side, not end to end): two bars bracket the ruler and a noise burst
   plays each time a flick is recognised. Tilt briskly left-right as if
   steering: nothing must fire. Tune `kQuakeShake` (`peakG` 0.6 is the bar
   between "flick" and "steering"; `maxGapMs` 200 the slowest accepted flick).
   The detector is fed without the long axis (`feedQuakeDetector`), because
   steering alone moved that axis past `suspectG` and froze the hero on every
   dodge; pure steering now stays under 0.2 g in the host test. Then start a
   run and steer hard: if the hero still stutters on reversals, a real hand is
   adding more across-the-bar motion than the test assumes: raise `suspectG`
   (0.3) or shorten `kSuspectFreezeMs` (200). Tap hard a few times while
   running: if the hero hitches on each tap, the knock is tripping `suspectG`
   too. If a flick walks him into a walker, lengthen `kRewindMs` (150, at most
   310 with the 32-entry history).
4. **Frame time.** The lane should move smoothly while tilting. If the run
   pauses by itself (`PAUSED ITSELF AFTER A STALL`) with nothing else on
   screen, the loop is slower than assumed: raise `kFrameMs` (33) first, then
   `kAutoPauseGapMs` (250). Motion check's `RATE` should stay above 60 Hz
   during a run; lower means the flush is starving the sensor.
5. **Picture.** The lane must be upright and unmirrored in both Handedness
   settings (hero on the left, gate on the right, floor line at the bottom).
   Mirrored or upside down means `DisplayManager::flushColumnsDirect`
   (foundation), not this mode.
6. **Touch and idle.** Rest a thumb on the glass during a run: within a
   second the footer must read `LIFT THUMB - TAP TO POKE`, and clear when it
   lifts. If slow taps poke too late or resting thumbs poke on lift, change
   `kTouchRestMs` (600). Put the bar down mid-run: it must pause after 20 s.
   If it pauses while you play, or never pauses on the table (speaker
   vibration, a wobbly surface), tune `kIdleTiltDeltaG` (0.04) and
   `kIdleStillMs` (20000); `kIdleNoProgressMs` (120000) is the backstop.
7. **Feel.** Corridor 1 must be clearable by tilt alone (lean on the block).
   If runs feel unfair, the first knobs are `kCollapseBaseSpeedPxS` (24),
   `kWalkerBaseSpeedPxS` (40), `kLavaOffBaseMs` (1500) and `kPokeReachPx`
   (34); the host tests will tell you if a change breaks solvability.

## Not built

Boss, spawners, conveyors, lives and a level editor were cut on purpose. The
ghost is not persisted. There is no daylight-saving rule: the day number comes
from `lab_tz_min`.
