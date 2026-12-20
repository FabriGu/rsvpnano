# Lab > Pager

The bar sits on the desk and other programs talk to it over Wi-Fi: messages,
progress lanes and yes/no questions. Status: **compiled and host-tested only;
nothing here has run on a device yet.** Start with the first-flash checklist.

- Code: `src/lab/pager/` (device side), `src/lab/pager/core/` (Arduino-free logic),
  tests in `test/test_lab_pager/`, client in `tools/barpush.sh`.
- Verify: `pio test -e native_test -f test_lab_pager` and a build of both bar
  environments (see `src/lab/README.md` for the exact commands and the
  isolated `PLATFORMIO_CORE_DIR`).

## Using it

Open **Lab > Pager**. It joins the Wi-Fi network from Settings, then shows its
name (`rsvp-bar.local`) and its IP address. The address is always shown because
`.local` names do not resolve on every network; `BAR_HOST=<ip>` is the fallback.

| You do | The bar does |
| --- | --- |
| nothing | idle screen, dims to 8% after 20 s; a blinking dot = reachable, `OFFLINE` = not |
| tap a card | long message: replays it one word at a time at the reader's WPM; short: clears it |
| pick the bar up | same as a tap on a long unread card |
| swipe up or down | menu: BACK, CLEAR ALL, AUTO-START, DO NOT DISTURB, then the last 20 messages (tap one to replay) |
| lay it face-down | do not disturb: backlight off, no sound, touch ignored, messages wait |
| turn it face-up | soft note, "3 NEW", then the cards, urgent first |
| tap a half / tilt an end down and hold | answers a question |
| BOOT / PWR | the Lab's standard meaning (Lab list / main menu) |

The Pager refuses to open, with the reason on screen for 2 s, when: no Wi-Fi
network is configured, the boot-time update check still owns the radio, Wi-Fi
does not connect, `/config/pager.conf` has an unusable `key=` line, or the
battery is below 10%. It also closes itself when the battery drops below 10%.

With **AUTO-START: ON** a failed first connection does not close it: the bar
may simply have booted faster than the router (a power cut restarts both). It
stays open showing `OFFLINE` / `WAITING FOR WI-FI` and asks again every 10 s.

A message reopened from the menu stays on screen until tapped, unless a new
message arrives: that one takes the screen. A replay cut short by a question
or by do-not-disturb does not count as read; the message comes back as a card.
If the motion sensor stops answering mid-session, face-down ends (the screen
comes back on) and the idle screen says `NO MOTION SENSOR` until it returns.

## HTTP API (port 80)

All text is clamped and folded to what the fonts can draw (typographic quotes
and dashes become ASCII, unknown characters such as emoji become `?`).

| Request | Parameters | Reply |
| --- | --- | --- |
| `POST /say` | body = the text (send `Content-Type: text/plain`), or `msg=`; `p=quiet\|normal\|urgent`, `t=` title, `from=` tag | `OK`; `400` with a hint when the text is empty |
| `GET\|POST /meter` | `id` (required, 15 chars), `v`, `max`, `label`, `note`, `state=running\|waiting\|done\|failed`; `v=-1` removes | `OK`; `400` with the reason; `404` removing an unknown id |
| `POST /ask` | `q` (required), `a` (default YES), `b` (default NO), `t` seconds (default 120, 5..3600) | `{"id":7}`; `409` while another question is pending |
| `GET /answer` | `id` | `{"state":"pending\|answered\|expired","answer":"YES","side":0}`; `404` for an id that is not the current question |
| `GET /status` | | JSON: unread, waiting, view, dnd, clock, log, meters, ask |
| `GET /debug` | | text: accelerometer, flip state, RSSI, heap, uptime, reconnects, IMU rate, clock, speaker, log |
| `GET /` | | a small HTML form that posts `msg=` |

- **Why `text/plain`:** the pinned Arduino-ESP32 2.0.9 web server throws away a
  form-encoded body that has no `=`, so `curl -d hello` arrives empty. Use
  `curl -H 'Content-Type: text/plain' --data-binary 'hello' rsvp-bar.local/say`
  or `curl -d msg=hello rsvp-bar.local/say`.
- **Limits:** bodies over 2048 bytes get `413`; text 500 characters, title 32,
  label 15, note 40, question 60 (wraps onto two lines past about 45), option 12.
- **Priorities:** `quiet` goes to the history only. `normal` chimes (at most
  once per 10 s) and shows a card; four or more within 10 s collapse into one
  "N NEW" card. `urgent` plays three rising notes, shows an inverted pulsing
  card and re-beeps every 60 s for at most 5 minutes until tapped.
- **Meters:** at most 3 lanes; a fourth evicts a finished lane first, else the
  least recently updated. With `v` and `max` a lane shows `28% - 41M LEFT`;
  with only `state` it shows the state and how long. `v >= max` or `state=done`
  plays the arpeggio and shows `DONE IN 1H 12M`; `state=failed` plays two low
  notes. A lane with no update goes grey after 10 minutes, posts one
  `<LABEL> STALLED` message after 15, and is removed after an hour. Finished
  lanes stay 10 minutes; a tap on the meter screen clears finished and stale ones.
  That silence rule applies to state lanes too, so a long job must repeat its
  `state=running` every few minutes (the elapsed time keeps counting);
  `bar run` does this for you.
- **`side` in `/answer`:** 0 = option A (left half), 1 = option B, -1 = none.
  Scripts should compare `side`, not the folded answer text.

### Access key

By default anyone on the network can post. To require a key, put a line
`key=<letters, digits, . _ ->` (up to 64 characters) in `/config/pager.conf` on
the SD card; every request then needs `k=<key>` (query string) or gets `401`.
This is a shared secret sent in clear text over HTTP: it keeps accidents and
housemates out, nothing more. Keep the key out of the repository
(`BAR_KEY` in your shell environment for `barpush.sh`).

## tools/barpush.sh

```sh
alias bar=/path/to/rsvpnano/tools/barpush.sh
bar say build is green
bar say -p urgent -t DEPLOY "prod is down"
bar meter -l TRAIN train 14 50            # value 14 of 50
bar meter -s waiting -n "queue 3" train
bar run -- pio run -e waveshare_esp32s3_touch_lcd_349_rev1   # lane while it runs, exits with its status
bar ask "SHIP IT?" YES NO && git push     # exit 0 = first option, 1 = second, 2 = expired / unreachable
bar status; bar debug
bar --dry-run say hi                      # prints the curl command, sends nothing
```

`bar run` repeats `state=running` every 4 minutes while the command runs
(`RUN_HEARTBEAT_S` in the script), so a healthy long job never turns grey or
`STALLED`; a job whose wrapper was killed does, which is the point. Ctrl-C ends
the command and the lane becomes `FAILED` with `EXIT 130`.

Every request uses `curl -4 -s -m 2 --connect-timeout 1` and never fails the
calling script. If the bar does not answer, the text goes to stderr and, on
macOS, to a notification. `BAR_HOST` (default `rsvp-bar.local`) and `BAR_KEY`
come from the environment.

### Snippets

Coding-agent stop hook (Claude Code `settings.json`): the bar chimes when the
agent hands the turn back.

```json
{ "hooks": { "Stop": [ { "hooks": [
  { "type": "command", "command": "/path/to/tools/barpush.sh say -f AGENT your turn" }
] } ] } }
```

PlatformIO post-build hook. Save as `tools/bar_notify.py` and add
`extra_scripts = post:tools/bar_notify.py` to your own environment (not part of
this branch). Post actions only run after a successful build; for failures use
`bar run -- pio run ...`.

```python
Import("env")
import subprocess

def notify(source, target, env):
    subprocess.call(["tools/barpush.sh", "say", "-f", "PIO", "built " + env["PIOENV"]])

env.AddPostAction("buildprog", notify)
```

tqdm, at most one push per second (plus the final one):

```python
import time, urllib.parse, urllib.request
from tqdm import tqdm

class BarTqdm(tqdm):
    """tqdm that mirrors itself on the bar as the lane 'train'."""
    bar_host = "rsvp-bar.local"
    _pushed = 0.0

    def update(self, n=1):
        shown = super().update(n)
        finished = bool(self.total) and self.n >= self.total
        if self.total and (finished or time.monotonic() - self._pushed >= 1.0):
            self._pushed = time.monotonic()
            query = urllib.parse.urlencode({"id": "train", "v": self.n, "max": self.total})
            try:
                urllib.request.urlopen(f"http://{self.bar_host}/meter?{query}", timeout=1).close()
            except OSError:
                pass  # a missing bar must never slow or stop the training loop
        return shown
```

## Files and preferences

- `/inbox/pager.log`: one line per message, `epoch<TAB>priority<TAB>title<TAB>text`
  (epoch 0 = the clock was not set). Text is stored in the reader's 8-bit
  encoding, not UTF-8. Rotated to `/inbox/pager.old` at 256 KB; on entry only
  the last 8 KB are read. No card: the Pager works, the idle screen says the
  history is not saved.
- `/config/pager.conf`: optional `key=` line (see above).
- Preference `pg_zsign`: which way the accelerometer's Z axis points out of
  the screen (+1 / -1), learned once. Preference `lab_boot` = `pager` is the
  AUTO-START row. Tilt direction uses `lab_xflip` from Lab > Motion check.

## First-flash checklist

1. **Lab > Motion check** first: make the dot roll to the low end (tap once if
   it climbs). The Pager's tilt-to-answer uses the same setting.
2. Open the Pager. Expect `CONNECTING`, then the idle screen with name and IP.
   From a computer: `curl http://<ip>/debug` (then try `rsvp-bar.local`).
3. First open asks `LAY ME FLAT, SCREEN UP, AND TAP` and waits up to 30 s. Do
   it once; `/debug` then shows `flip_z_sign: 1` or `-1`. Skipped prompts come
   back next time; until then only the menu's DO NOT DISTURB row works.
4. `bar say hi` -> chime and card. `bar say one two three four five` -> card,
   tap or pick up -> word replay.
5. Lay it face-down -> backlight off within about half a second; send two
   messages; turn it over -> soft note, "2 NEW", cards.
6. `bar ask "TEST?" LEFT RIGHT; echo $?` and answer by tap, then again by tilt.
   Repeat it a dozen times: the question must appear every time, and a
   `bar meter train 14 50` lane must stay (both once vanished at random on a
   clock mix-up that host tests could not see). Try a 60-character question:
   two lines, clear of the countdown.
7. `bar run -- sleep 5` -> lane, then arpeggio. `bar run -- false` -> two low notes.
8. Switch the router off for a minute: `OFFLINE` appears once the radio
   notices (several seconds), and it comes back by itself (see `reconnects` in `/debug`), and `rsvp-bar.local` resolves again.
9. Check `/debug`: `tiny_font_table: ok`, `imu_rate_hz` well above 50, and
   write down `heap_min_free` after a flood of requests (it should stay level).

## Tuning (all in `src/lab/pager/core/PagerTuning.h`, sounds in `PagerCues.h`)

| Symptom | Constant | Default |
| --- | --- | --- |
| a knock on the desk starts the replay | raise `kRaiseG` or `kRaiseHoldMs` | 0.25 g, 80 ms |
| picking it up does nothing | lower `kRaiseG` / `kRaiseHoldMs` | |
| goes dark when merely tilted / never goes dark | `kFlipThresholdG`, `kFlipHoldMs` (and re-learn `pg_zsign`: erase the pref) | 0.75 g, 400 ms |
| flickers between dark and lit at an angle | widen the gap between `kFlipThresholdG` and `kFlipExitG` | 0.75 / 0.50 |
| "NOT FLAT YET" on a flat desk | lower `kZCalibrateMinG` | 0.80 g |
| tilt answers too eagerly / not at all | `kTiltAnswerG`, `kTiltAnswerHoldMs`, `kTiltLevelG` | 0.35 g, 500 ms, 0.15 g |
| tilt picks the wrong side | flip the axis in Lab > Motion check | |
| a tap meant for one screen acts on the next | raise `kTapGuardMs` | 250 ms |
| chimes too often / too rarely | `kChimeMinGapMs`, `kUrgentChimeMinGapMs` | 10 s, 3 s |
| bursts collapse too early / too late | `kBurstCount`, `kBurstWindowMs` | 4 in 10 s |
| urgent nags too long | `kUrgentRebeepMs`, `kUrgentMaxMs` | 60 s, 300 s |
| idle screen too dark / dims too soon | `kIdleDimPercent`, `kIdleDimAfterMs` | 8%, 20 s |
| slow to notice Wi-Fi came back | `kReconnectAfterMs` | 10 s |
| lanes go grey / alert / vanish too soon | `kMeterStaleMs`, `kStallAlertMs`, `kMeterAbandonMs`, `kMeterFinishedLingerMs` (keep `RUN_HEARTBEAT_S` in `barpush.sh` well below the first) | 10 min, 15 min, 60 min, 10 min |
| `NO MOTION SENSOR` flashes up although the sensor works | raise `kImuLostMs` | 3 s |
| screen updates feel choppy, or requests feel slow during floods | `kMinRenderGapMs`, `kMeterRedrawMs` | 100 ms, 250 ms |
| sounds too quiet, harsh or inaudible | note tables in `PagerCues.h` (the speaker is weak below ~300 Hz) | |

## Known limits

- The web server reads a whole request before any handler runs. A client that
  announces a body and then stalls can hold the main loop for up to 5 s
  (the library's `HTTP_MAX_POST_WAIT`), and the 413 for an oversized body is
  only sent after the body has been read.
- One question at a time; a second `/ask` gets `409`.
- History is the last 20 messages. The menu's DO NOT DISTURB is per session.
- Below 10% battery the Pager will not stay open, even on USB power: the
  firmware does not tell a mode whether it is charging.
- Ages (`2M AGO`) for messages from an earlier session need a set clock; the
  Pager sets it from the network once per session when it can.
