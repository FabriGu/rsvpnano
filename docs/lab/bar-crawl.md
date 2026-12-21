# Bar Crawl

Lab > Bar Crawl. A tilt-driven one-line dungeon: the whole 640 px bar is the
dungeon and the joystick. Five short corridors (seven on Sundays), scored by
time against the bot's PAR, with one committed attempt a day.

**Status:** compiles for both bar-board revisions and passes its host tests.
It has **never run on hardware**; do the tuning pass below on first flash.
Lab contract and first-flash checklist: [../lab-modes.md](../lab-modes.md);
style: [../lab-style.md](../lab-style.md). Run **Lab > Motion check** first.

## Controls

| You do | It does |
|---|---|
| Tip the bar | The hero runs downhill. Boulders roll with the same tilt at 0.6x. |
| A contact lands on the glass | Poke (`TouchStart`): kills walkers within 34 px for 120 ms; 250 ms cooldown. Releases and swipes do nothing in a run. |
| Tilt the right end down to full speed, hold 500 ms | Starts a run from the title or the result (2 px accent meter at y 170). The bar must be level once first, so a run that ends tilted toward the exit cannot start the next (the result footer says `LEVEL THE BAR, THEN TILT AGAIN` while it waits). No tap needed: a tap says `NO TAP NEEDED - TILT RIGHT END DOWN`. |
| Swipe up or down on the title | Options: `Sensitivity: Low/Med/High` (deliberate tap cycles and saves), `Back`. |
| BOOT tap | Run: pause. Pause: Lab list (a daily stays DNF). Options: title. Elsewhere: Lab list. |
| PWR tap | Run: nothing, on purpose, so a grip cannot quit. Elsewhere: main menu. |
| BOOT hold | Standby, as everywhere (a live run is dropped). |

Identity is shape and height, never colour alone (it reads in the amber theme):

| Thing | Shape | Rule |
|---|---|---|
| Hero | full-height slab, 2 px notch on the side he faces | starts at x 56 |
| Boulder | 20 px block standing on the floor, 40% tall, clipped corners, ink | he rides its back at 0.6x; crushes walkers, melts in live lava, vanishes at the exit |
| Walker | half-height saw teeth; 4 px taller while charging | charges inside 140 px; touching one is death |
| Lava | floor bar: 20% embers (off), 60% flicker (warn), 100% with gaps (live) | only live lava kills |
| Collapse | hatch from the left edge; the two leftmost columns blink for 500 ms first | starts after 2.5 s; standing still loses |
| Exit / ghost | blinking dashed gate at x 590 / 2 px hero outline | ghost: session best on today's corridors |

No lives: a death is a 700 ms burst, the corridor restarts and 3 s are added
(`+3` in accent next to the clock for 1.5 s). The clock stands still during the
burst and the 500 ms wipe between corridors.

## Daily rules

- **Committed at start.** The day's attempt is saved the moment the run starts
  (`startDailyRun`). Quitting, standby or a dead battery leave it **DNF**
  (`bc_day_ms` 0); there is no retry. The streak counts the day you showed up:
  +1 when the last committed day was yesterday, else 1.
- **PAR** is the scripted player (`core/BarCrawlBot.h`) on the same corridors at
  Med, computed once per (seed, twist) and cached; 0 (no par) if it needs more
  than 180 s. The best is **vs par** (`bc_best_vp`), so it is fair across days.
- **Weekday twists** (`twistForDay`): SUN 7 corridors, MON plain, TUE collapse x1.4,
  WED plain, THU saw speed x1.4, FRI plain, SAT lava-on x1.5. The bot finishes every
  generated corridor of every twist in the host tests.
- **First run free:** with no completed run and no daily ever committed, the
  first run is random practice ("FIRST RUN IS PRACTICE" on the title).
- After the attempt: practice on today's corridors and twist, against the
  session ghost. No clock: random practice only ("RANDOM PRACTICE").
- A run that crosses midnight scores the day it started. A stored day up to 2
  days ahead (a time-zone change) still counts; further ahead is a wrong clock.
- Result footer right: one mark per corridor, `#` clean, `X` a death
  (`##X##`), the spoiler-free share line next to the date in the header.

## Where things are

| File | What |
|---|---|
| `BarCrawlMode.{h,cpp}` | control: lifecycle, input, the run, the daily commit, sound |
| `BarCrawlScreens.cpp` | what each screen shows (title, footer, HUD, pause) |
| `BarCrawlView.{h,cpp}` | drawing on the Lab grid with `lab::ui`; text inside x 60..580 |
| `BarCrawlPrefs.{h,cpp}`, `BarCrawlText.h` | preferences; on-screen strings (static_asserted) |
| `core/BarCrawlTuning.h` | every knob the tuning pass names, then the rules |
| `core/BarCrawlGame`, `CorridorGen`, `BarCrawlLane` | rules (10 ms steps), seeded generator and twists, lane columns |
| `core/BarCrawlDaily.h`, `BarCrawlBot.h`, `BarCrawlGhost.h`, `BarCrawlInput.h` | daily and run plan, bot and par, ghost, start gate and idle watch |

Everything under `core/` is Arduino-free and host-tested. Run screen bands:
header y 0..26, lane y 30..142 (`flushColumnsDirect` every 33 ms), footer
y 146..172 (hints only for the first 3 runs).

## Preferences

| Key | Type | Meaning |
|---|---|---|
| `bc_sens` | uchar 0-2 | tilt sensitivity Low / Med (default) / High |
| `bc_day` | int | local day number of the last committed attempt |
| `bc_day_ms` | uint | its time; 0 = DNF |
| `bc_streak` | ushort | consecutive days ending at `bc_day` |
| `bc_best_vp` | int | best run minus par, ms (INT32_MAX = none) |
| `bc_runs` | ushort | completed runs of any kind, capped at 0xFFFF |

`bc_best_ms` from the first version is **no longer read**: raw times across days
are not comparable. Also reads `lab_xflip`. The ghost is RAM only.

## When something is missing

| Situation | What you see |
|---|---|
| No motion sensor | notice `NO MOTION SENSOR` / `BAR CRAWL STEERS BY TILTING THE BAR` / `BOOT FOR LAB LIST`; tap or BOOT leaves |
| Sensor stops answering (500 ms) | title: `NO MOTION DATA - SENSOR STOPPED ANSWERING` instead of the ruler, and no start; result: the same text in the footer instead of the hint; run: pauses, header `NO MOTION DATA`; a resume tap then ticks and says `NO MOTION DATA - CANNOT RESUME` |
| Loop stall > 250 ms / bar still 20 s / no clear 2 min | pause header `STALLED` / `BAR PUT DOWN` / `NO PROGRESS` |
| Clock not set | title `RANDOM PRACTICE`, `LAB > SET CLOCK FOR THE DAILY`, footer `CLOCK NOT SET - PRACTICE ONLY` (rotates every 4 s) |
| No speaker | footer `NO SPEAKER - WATCH THE FLASHES` (rotates); every cue has a visual twin |
| A save fails | accent footer note: `STORAGE ERROR - RUN NOT SAVED` (start), `- DAILY NOT SAVED` (result), `- SENSITIVITY NOT SAVED` |

## Gotchas

- Poke is TouchStart on purpose - a stray contact costs only the 250 ms
  cooldown; release-only pokes were invisible under a resting thumb.
- There is no shake or flick control: it fought the steering axis, and the
  bot proves every corridor is solvable by tilt and poke alone.
- The start gate needs a level bar after every reset; NaN (no sample) is
  neither level nor full, so a frozen sensor can never start a run.

## Verify

From the worktree root, with the isolated PlatformIO core (never upload or monitor):

```
export PLATFORMIO_CORE_DIR=/Users/fabrizioguccione/Projects/rsvpnano-wt/.platformio-core
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev1
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev2
pio test -e native_test -f test_lab_barcrawl
```

## The one on-device tuning pass

In order, once, after Motion check passes. Each step names constants in
`core/BarCrawlTuning.h`.

1. **Tilt sign.** On the title, tip the bar: the ruler dot must roll to the low
   end in both Handedness settings. If it climbs, fix it in Motion check
   (`lab_xflip`), not here.
2. **Sensitivity.** Inner ticks are the dead zone, outer ticks full speed. If the
   hero creeps flat, raise `kTiltDeadG` (0.07); if full speed needs an awkward
   angle, lower `kTiltFullG` ({0.48, 0.38, 0.28}); laggy or jittery: `kTiltTauMs`
   (70). The start hold is `kStartHoldMs` (500) at full speed.
3. **Picture.** The lane must be upright and unmirrored in both Handedness
   settings; if not, it is `flushColumnsDirect` (foundation), not this mode.
4. **Frame time.** If a run pauses itself `STALLED`, raise `kFrameMs` (33), then
   `kAutoPauseGapMs` (250). Motion check's `RATE` should stay above 60 Hz.
5. **Touch.** Every contact landing must poke (brackets at reach), even with a
   thumb resting on the glass; it is the 250 ms `kPokeCooldownMs` that limits it.
6. **Idle.** Put the bar down mid-run: it must pause after 20 s. Tune
   `kIdleTiltDeltaG` (0.04), `kIdleStillMs` (20000); `kIdleNoProgressMs` (120000).
7. **Feel.** Corridor 1 must be clearable by tilt alone. First knobs:
   `kCollapseBaseSpeedPxS` (24), `kWalkerBaseSpeedPxS` (40), `kLavaOffBaseMs`
   (1500), `kPokeReachPx` (34); the twist factors. The host tests say if a change
   breaks solvability (and PAR follows automatically).

## Not built

Boss, spawners, lives, an editor, the reader "today unplayed" nudge, a stateful
Lab-list label, history, a web port. No daylight-saving rule (`lab_tz_min`).
