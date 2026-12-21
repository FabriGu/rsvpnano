# Lab modes

The Lab is a set of small modes for the bar board (Waveshare ESP32-S3 Touch
LCD 3.49, both revisions). It is compiled only where `RSVP_LAB_ENABLED=1`;
other boards build without any of it and keep their menus unchanged.

Start with `src/lab/README.md` for how a mode plugs in and which files each
pick owns. This page is the contract. How a Lab screen looks, sounds and
reacts (grid, type, palette, gestures, cues, notices) is
[docs/lab-style.md](lab-style.md), backed by `src/lab/ui/LabUi.h`.

## Where it lives in the UI

- Main menu: Resume, Chapters, Books, Articles, **Lab**, Settings, Sync, Power off.
- Quick Settings (swipe up from the bottom edge in the reader): Resume reading,
  Brightness, Theme, Focus Timer, **Lab**, Sync.
- Lab list: Rainstick, Bar Crawl, Light Brush, Pager, Keepsakes, Motion check,
  Volume, Time zone, Set clock (Wi-Fi), Back.

Inside any mode the buttons mean the same thing unless the mode consumes them
to protect a live run:

| Button | Does |
|---|---|
| BOOT tap | back to the Lab list |
| PWR tap | main menu |
| BOOT hold or triple tap | standby; waking lands on the Lab list |

## Framework contract

### `lab::Mode` (`src/lab/LabMode.h`)

| Call | When | Rules |
|---|---|---|
| `enter(host, nowMs)` | the row is tapped, or auto-open after boot | may block briefly (sensor setup) |
| `update(host, nowMs)` | every main loop while the mode is on screen | not called while its text entry is open or a low-battery notice is up; draw animation frames from here |
| `render(host, full)` | after `enter()`, and with `full = true` whenever something else painted the screen | `full` must repaint everything |
| `onTouch(host, event, nowMs)` | every touch event | raw events; use `core::TouchTracker` to classify |
| `onButton(host, event, nowMs)` | every button event | return `true` to consume; `false` gives the standard meaning above |
| `onTextEntry(host, value, committed)` | the keyboard closed with Save or Cancel | a full render follows on the next loop |
| `keepAwake()` | every loop | `true` stops the idle timer sending the device to standby |
| `exit(host)` | every way out | idempotent; the single cleanup for audio, Wi-Fi, gyro, brightness, files |

Every exit goes through `App::closeLabMode()`: BOOT, PWR, `requestExit()`,
standby (button or idle timeout), power off, sleep, the low-battery shutdown, a
jump back to the reader. It calls `exit()` and then, regardless of what the mode
did, stops `lab::sound` and `lab::audio`, turns the gyro off, turns Wi-Fi off
(unless the boot-time update check owns the radio), restores the user's
brightness and the reader orientation. Leaving a Lab text entry with a button
closes the mode without calling `onTextEntry`.

### `lab::Host`

| Call | Notes |
|---|---|
| `display()` | the `DisplayManager`; use the `canvas*` calls and `flushColumnsDirect` |
| `prefs()` | NVS namespace `rsvp`; keys are at most 15 characters, use your prefix |
| `storageReady()` | SD card mounted |
| `reader()` | `ReaderSnapshot`: title, path, chapter, current sentence (at most 40 words), word index and count, progress |
| `orientation()`, `readerWpm()` | for `lab::longAxisG` and word pacing |
| `wifiCredentials(ssid, pass)` | `false` when no network is configured; connect with `net::connectStation`, disconnect in `exit()` |
| `otaCheckBusy()` | `true` while the boot-time update check owns the radio: do not start Wi-Fi |
| `userBrightnessPercent()`, `batteryPercent()`, `batteryPresent()` | |
| `requestExit()` | deferred to the next loop, safe from any handler |
| `requestTextEntry(title, prompt, initial, maxLen)` | opens the on-screen keyboard |
| `setAutoOpenOnBoot(id)` | pref `lab_boot`; the mode is reopened once after boot (after the boot book and the update check), only if the reader is still paused and no button or touch input has arrived since boot; if the update prompt opens first, it is reopened after the prompt is answered; `nullptr` clears |
| `currentPosition(path, index)`, `savedPositionFor(path)` | reading positions; `kNoSavedPosition` when unknown |
| `openBookAt(path, index, expectFirstWord, stayInLab)` | `Ok`, `BookNotFound`, or `BookChanged`; on failure the previous book is reloaded |

### Reader hook and standby face (Keepsakes)

- `lab::keepsakeReaderHook()`: `update()` runs every loop while the reader is
  paused or playing; `onReaderLeave()` runs when the reader is left for a menu,
  standby, sleep or power off. `ReaderHookHost` offers word access,
  `seekAndReplay`, `showFooterNote(text, ms, urgent)` (shown even while
  playing; `urgent` draws it in the accent colour), `cancelTouch`
  and `cue(core::Cue)` (a palette cue at Lab Volume, blocking for its length).
- Companion Sync serves `GET /api/keepsakes` (read-only): every
  `/keepsakes/*.md` streamed as one Markdown file, linked from its page.
- `lab::keepsakeStandbyFace()`: Settings > Display > Screensaver cycles Life,
  Maze, Voronoi, **Quotes**, Screen off. `begin()` returning `false` falls back
  to Life.

### Display canvas

`canvasClear / canvasFillRect / canvasTinyText / canvasSerifText` draw into a
640 x 172 canvas; `canvasFlush()` sends it (about 35 ms),
`canvasFlushBand(y0, y1)` sends some rows. `flushColumnsDirect(y0, y1, fn, ctx)`
skips the canvas and asks `fn` for one column at a time, which is the fast path
for animation. Landscape only.

- Colours are RGB565; `canvasPixels()` and `ColumnFn` buffers hold panel-order
  pixels (`DisplayManager::toPanel`).
- The tiny font has: space `! " # % & ' ( ) * + , - . / 0-9 : ; < > ? A-Z _`.
  There is no `=`; lower case is drawn as upper case.
- Serif text is anti-aliased against the theme background, so draw it on the
  background colour.

### Rules for `core/` folders

Anything under a `core/` folder is Arduino-free (`cstdint`, `cmath`, `cstring`,
`atomic`, `algorithm` only), allocates nothing after construction, lives in
namespace `lab::core` or `lab::<pick>`, and has a host test in
`test/test_lab_<pick>/`.

## Preference keys

| Key | Type | Meaning |
|---|---|---|
| `lab_xflip` | bool | long-axis sign flipped in Motion check |
| `lab_vol` | uchar 0-3 | Lab volume: -12, -6, 0 (default), +6 dB |
| `lab_tz_min` | short | time zone, minutes east of UTC |
| `lab_boot` | string | mode id to reopen once after boot |
| `scrn_sv` = 7 | uchar | the existing screensaver key, new value "Quotes" |
| `rs_mat` | uchar | Rainstick: material |
| `rs_timer` | uchar | Rainstick: timer 0..3 |
| `bc_sens`, `bc_day`, `bc_day_ms`, `bc_streak`, `bc_best_vp`, `bc_runs` | | Bar Crawl: sensitivity, daily attempt (committed at start, 0 ms = DNF), streak, best vs PAR, completed runs (`bc_best_ms` no longer read) |
| `lb_text`, `lb_src`, `lb_pace`, `lb_lat` | string, uchar x3 | Light Brush: text, source, pace, latency step |
| `lb_color`, `lb_slit`, `lb_wide`, `lb_mirror`, `lb_flip` | bool | Light Brush: rainbow, wide slit, wide pitch, mirror, flip top end |
| `pg_zsign` | char | Pager: which way is face up, learned when it lies flat and still for 5 s after a screen-up tap; `Face-down: learn again` in its list clears it; Auto-start is `lab_boot` = `pager` |
| `ks_on`, `ks_knock`, `ks_snd`, `ks_ret`, `ks_tip` | | Keepsakes: switches, the return point (one blob), the one-time tip shown |

Every key above is distinct, at most 15 characters, and none starts with a
prefix the rest of the firmware uses. A new mode takes a new prefix.

## Build and verify

From the repository root, always with the isolated PlatformIO core:

```
export PLATFORMIO_CORE_DIR=/Users/fabrizioguccione/Projects/rsvpnano-wt/.platformio-core
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev1
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_lcd_349_rev2
RSVP_FIRMWARE_VERSION=dev pio run -e waveshare_esp32s3_touch_amoled_241   # proves the Lab is gated off
pio test -e native_test
```

## Integrated build (branch `fun/lab`)

`fun/lab` is `fun/foundation` plus the five mode branches, merged without
conflicts (no mode touched a shared file). Status: **compiled and host-tested
only; nothing has run on a device.**

Who holds what, and why two holders never overlap. The App state decides:
only one of these rows is live at a time, and `App::closeLabMode()` stops
audio, the gyro and Wi-Fi on every way out of a mode.

| Where | Who | Speaker | Motion sensor | Wi-Fi | SD |
|---|---|---|---|---|---|
| Reader | Keepsake capture (reader hook) | `lab::sound` (blocking cues via `ReaderHookHost::cue`) | accelerometer | - | `/keepsakes` |
| Lab > Rainstick | | `lab::audio` (own synth) | accelerometer | - | - |
| Lab > Bar Crawl | | `lab::sound` | accelerometer | - | - |
| Lab > Light Brush | | `lab::sound` | accelerometer + gyro | - | - |
| Lab > Pager | desk display: folding message cards, up to five coding-agent / job lanes (`barpush.sh hook`), yes/no asks | `lab::sound` | accelerometer | station, HTTP port 80, mDNS `rsvp-bar` | `/inbox`, `/config/pager.conf` |
| Lab > Keepsakes | | `lab::sound` | - | - | `/keepsakes` |
| Lab > Motion check | | - | accelerometer + gyro | - | - |
| Standby, "Quotes" | Keepsake face | - | - | - | `/keepsakes` (read) |

- The app beep (`Board::Audio::beep`, focus timer) sets the codec volume to
  its own level on every call (`Es8311::prepareOutput`), and the Lab audio
  engine, including the reader's blocking Keepsake cue, sets Lab Volume on
  every start, so neither inherits the other's.
- Pager and Companion Sync both serve port 80; Pager closes its server, mDNS
  and the radio in `exit()`, and Sync cannot be reached without leaving it.
- Memory, rev1 (rev2 is the same): RAM 115,680 of 327,680 bytes static
  (35.3%; 83,476 before the Lab), flash 2,464,677 of 6,553,600 (37.6%;
  2,330,633 before). Static RAM by mode: Pager 16.9 KB, Light Brush 5.6 KB,
  Bar Crawl 4.8 KB, Rainstick 1.4 KB, Keepsakes 0.9 KB, foundation 2.5 KB; it
  is resident whether or not the mode is opened. Rainstick also takes 42 KB of
  internal heap while open and says `OUT OF MEMORY` on screen if it cannot.

## First-flash checklist

None of this has run on hardware yet. Do it in this order; each step names the
constant to change if it is off.

1. **Lab > Motion check first.**
   - Header says `IMU OK` and `GYRO OK`. `IMU MISSING`: check the address in
     `WaveshareLcd349::ImuWiring::kAddress` (the code also tries 0x6A).
     `IMU READ FAIL` (readings hidden): the sensor answered at first and then
     stopped for more than 500 ms; see `[lab-imu]` in the serial log.
     `GYRO FAIL`: check `kCtrl3Gyro1024dps224Hz` and the CTRL7 bit in
     `src/lab/hal/MotionSensor.cpp`.
   - Tilt the bar: the dot must roll to the **low** end. If it climbs, tap the
     screen once (stores `lab_xflip`). Only a quick tap counts (350 ms,
     `kGestureDeliberateTapMaxMs`), so a resting thumb cannot flip it. If it is wrong in only one of the two
     hand settings, the bug is in `lab::core::longAxisSign`.
   - Lying still, AX/AY/AZ total about 1 g (`MotionSensor::kAccelGPerLsb`).
   - `RATE` reads roughly 60 to 125 Hz. Much lower means the loop is slow;
     picks tolerate 40 ms holes, not more.
   - Shake it: the HP bar passes the 0.9 tick and `SHAKE` updates. Set it down
     firmly: no `SHAKE`. Tune `ShakeConfig` defaults in
     `src/lab/core/ShakeDetector.h` (each pick has its own config).
   - Slowly rotate the bar: the three GYRO numbers move and return to about 0
     (`MotionSensor::kGyroDpsPerLsb`).
2. **Lab > Volume.** Each tap plays one tone (the Beat cue) at the new level.
   A `NO SPEAKER` notice means the Lab audio path did not start: see
   the serial log (`[lab-audio]`). No notice and no tone: check the speaker. Too loud or quiet: `lab::audio::kDacLevels`.
   The focus timer's beep is unchanged and stays at its old level; the
   Keepsake confirm in the reader now plays at Lab Volume.
3. **Lab > Set clock (Wi-Fi)**, after choosing a network in Settings > Wi-Fi.
   It should show the local date and time and `SAVED TO CLOCK CHIP`. Power-cycle and
   open Motion check: the `CLOCK` line must still be right. `RTC MISSING` (or `CLOCK CHIP MISSING` after setting it):
   check `WaveshareLcd349::RtcWiring::kAddress`. Set **Time zone** first; there
   is no daylight-saving rule.
4. **Each mode row** opens its mode (no row is a stub any more). In every
   mode BOOT returns to the Lab list, PWR to the main menu, BOOT hold goes to
   standby and wakes on the Lab list; a mode only keeps a button during a live
   run. Then work through each mode's own first-flash section:
   `docs/lab/rainstick.md`, `bar-crawl.md`, `light-brush.md`, `pager.md`,
   `keepsake.md`.
5. **Screen orientation.** Motion check text must be upright and unmirrored
   in both Settings > Display > Handedness settings. Columns drawn with
   `flushColumnsDirect` are first exercised by the picks; if a pick's picture
   is mirrored or upside down, the mapping is in
   `DisplayManager::flushColumnsDirect`.
6. **Settings > Display > Screensaver** cycles to "Quotes"; with no Keepsakes
   data it shows Life.
7. **Nothing else changed**: the reader, menus, focus timer and beep behave as
   before.
