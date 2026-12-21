# Lab

Bar board only (`RSVP_LAB_ENABLED=1` in the two `lcd_349` environments). The
Lab is a list of small modes reached from the main menu and from Quick
Settings. Full contract, preference keys and the first-flash checklist:
[docs/lab-modes.md](../../docs/lab-modes.md).

## How a mode plugs in

1. Implement `lab::Mode` (`LabMode.h`) in your own folder.
2. Define your entry point from `LabModes.h` in your `*Mode.cpp`. (All five
   picks have done so; `StubMode.h` stays as the placeholder for a new row.)
   The registry and the App already call it; you
   do not touch `LabRegistry.cpp`, `App.*`, `DisplayManager.*` or
   `platformio.ini`.
3. Talk to the firmware only through `lab::Host` (display, preferences, reader
   snapshot, Wi-Fi credentials, text entry, book jumps) and the shared helpers
   below.
4. Put logic that can be tested without hardware in `<your folder>/core/`
   (no `Arduino.h`, no `String`, no heap after construction) and test it in
   `test/test_lab_<pick>/`. `core/*.cpp` is already in the `native_test` build.
5. `exit()` must undo everything `enter()` and `update()` started and be safe to
   call twice. Every way out of a mode goes through `App::closeLabMode()`, which
   calls it and then stops audio, Wi-Fi and the gyro regardless.

Drawing: the framework calls `render(host, true)` after `enter()` and whenever
something else painted the screen. Animate from `update()`.

## Who owns what

| Owner | Files |
|---|---|
| Rainstick | `src/lab/rainstick/**`, `test/test_lab_rainstick/**`, `docs/lab/rainstick.md` |
| Bar Crawl | `src/lab/barcrawl/**`, `test/test_lab_barcrawl/**`, `docs/lab/bar-crawl.md` |
| Light Brush | `src/lab/lightbrush/**`, `test/test_lab_lightbrush/**`, `docs/lab/light-brush.md` |
| Pager | `src/lab/pager/**`, `test/test_lab_pager/**`, `docs/lab/pager.md`, `tools/barpush.sh` |
| Keepsakes | `src/lab/keepsake/**`, `test/test_lab_keepsake/**`, `docs/lab/keepsake.md` |
| Foundation | everything else: `LabMode.h`, `LabModes.h`, `LabRegistry.*`, `StubMode.h`, `LabListMenu.h`, `core/`, `hal/`, `motioncheck/`, `src/app/AppLab.cpp` |

If a foundation API is missing or wrong, stop and report it. Do not patch a
shared file from a pick branch: the five branches only merge cleanly because
they never touch the same files.

## Shared helpers

How a screen should look, sound and react: [docs/lab-style.md](../../docs/lab-style.md).

| Header | What it gives you |
|---|---|
| `ui/LabUi.h` | `lab::ui`: the grid, scale, alpha and timing constants; `text`, `textRight`, `textCentered`, `header`, `footer`, `footerNote`, `notice`, `outlineRect`, `meter`, `tiltRuler` (draw only, never flush) |
| `ui/LabText.h`, `core/TinyText.h` | canonical strings (`kNoMotionSensor`, `kBackToLab`, ...); `core::tinyTextOk` to `static_assert` your own literals |
| `core/LabFormat.h` | `formatSeconds`, `formatDuration`, `formatCountdown`, `formatAge`, `formatDate` |
| `core/Cues.h` | `core::Cue` palette; play with `lab::sound::cue(c)` (or `cueBlocking` outside a mode) |
| `core/TouchGesture.h` `TapGuard` | `screenChanged(now)` on every screen change, `accepts(now)` before a tap (300 ms) |
| `hal/MotionSensor.h` | `MotionSensor::instance()`: `begin`, `poll` (new samples only), `enableGyro`; `lab::longAxisG` |
| `core/ShakeDetector.h` | shake detection with named thresholds, `onsetMs`, `suspect` |
| `core/MotionMath.h`, `core/Rng.h` | time-based low-pass, tilt, seeded random numbers |
| `hal/AudioEngine.h` | `lab::audio::start(fn, ctx)`, `stop`, `heartbeat` for a synth callback |
| `hal/LabSound.h`, `core/NoteSequencer.h` | `lab::sound::cue / note / rest / clear / tick` for cue sounds |
| `hal/WallClock.h`, `core/ClockMath.h` | `lab::clock::valid`, `epochUtc`, `localDayNumber`, `formatLocal` |
| `LabListMenu.h`, `core/TouchGesture.h` | a menu like the app's; tap / swipe classification |
| `display/DisplayManager.h` | `canvas*` drawing, `canvasFitTinyText`, `batteryLabel`, `flushColumnsDirect`, theme colours |
