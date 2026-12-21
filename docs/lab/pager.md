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
| nothing | idle screen; dims to 8% after 20 s untouched (any screen but a question, a replay, a pulsing urgent card); a blinking dot = reachable, `OFFLINE` = not |
| tap a card | long message: replays it one word at a time at the reader's WPM; short: clears it |
| leave a normal card alone for 45 s | it folds into the idle screen's `N NEW` (still unread); urgent cards never fold |
| pick the bar up | same as a tap on a long unread card; restarts the 45 s |
| tap the idle screen while it says `N NEW` | the list, on the newest message (a quick, deliberate tap) |
| swipe up or down | the list: the last 20 messages (tap one to replay), then `Do not disturb`, `Auto-start`, `Clear all`, `Face-down: learn again` (only once a side is learned), `Back` |
| tap a toggle / `Clear all` in the list | needs a quick tap; `Clear all` asks `Tap to clear - swipe to cancel` for 6 s. If the log files cannot be deleted nothing is cleared: Error cue, the list closes, and the idle footer shows `STORAGE ERROR - HISTORY NOT CLEARED` |
| tap `Face-down: learn again` | forgets `pg_zsign` (learned the wrong way up, or a new board) and closes the list; it is learned again as below. If the setting cannot be saved: Error cue and `STORAGE ERROR - FACE-DOWN NOT RESET` |
| tap the meter screen | clears finished, failed and stale lanes |
| lay it face-down | do not disturb: backlight off, no sound, touch ignored, messages wait |
| turn it face-up | a chime if anything waited (a tick if not); urgent cards first, everything else in `N NEW` |
| tap a half / tilt an end down and hold | answers a question (the half fills while you hold) |
| BOOT | closes the list, stops a replay; otherwise the Lab list |
| PWR | the Lab's standard meaning (main menu) |

The Pager refuses to open, with the reason on screen until a tap or BOOT,
when: no Wi-Fi network is configured (`WI-FI NOT SET`), the boot-time update
check still owns the radio (`RADIO BUSY`), Wi-Fi does not connect
(`WI-FI FAILED`), `/config/pager.conf` has an unusable `key=` line
(`BAD PAGER KEY`), or the battery is below 10% (`LOW BATTERY`). When the
battery drops below 10% mid-session it shows `LOW BATTERY` / `LEAVING` for
2.5 s and closes.

With **Auto-start: On** a failed first connection does not close it: the bar
may simply have booted faster than the router (a power cut restarts both). It
stays open showing `OFFLINE` / `NO WI-FI - RETRYING` and asks again every 10 s.

A message reopened from the list gives way to any new message and folds like
any normal card. A replay cut short by a question or by do-not-disturb does
not count as read; the message comes back as a card. If the motion sensor
stops answering mid-session, face-down ends (the screen comes back on) and
the idle footer says `NO MOTION SENSOR - TAP TO READ` until it returns.

## Screens

All on the Lab grid (header 0..26, body 26..146, footer 146..172); only the
band that changed is sent to the panel. The link corner (top right) is a dot
blinking once a second, or `OFFLINE`; `DND` before it while the list's
do-not-disturb is on.

- **Idle:** `PAGER  2026-12-21` top left. Body: first-run help
  (`RSVP-BAR.LOCAL  <ip>` and a `curl` example) until the first message, else
  `N NEW` as large as fits, else the local time, else `NOTHING NEW`. The
  footer rotates every 4 s through the newest message and its age, the
  address and every degraded note (`NO SD CARD - HISTORY NOT SAVED`,
  `NO SPEAKER - WATCH THE SCREEN`, `LAY ME FLAT, SCREEN UP, AND TAP`, ...).
- **Card:** title (or `MESSAGE` / `URGENT`) top left; the text as large as
  fits on one or two lines; `TAP TO READ - N MORE WORDS`, `TAP TO CLEAR` or
  `TAP TO CLOSE` and the age (or `+N WAITING`) below. Urgent cards pulse
  inverted for 5 minutes, then hold steady in the accent colour until tapped.
- **Replay:** one word at a time, its focus letter (the reader's ORP) in the
  accent colour at a fixed x, one size for the whole message, a progress
  track at the bottom.
- **Meters:** one lane as a large box, two to five as rows. Waiting lanes are
  in the accent colour and pulse for their first minute; done lanes are solid;
  failed lanes stay (accent text) until the screen is tapped.
- **Ask:** the question and an `M:SS` countdown in the header, the two options
  as halves; `ANSWER SENT` after an answer, `EXPIRED - NO ANSWER SENT` for
  1.5 s when time runs out.

## HTTP API (port 80)

All text is clamped and folded to what the fonts can draw (typographic quotes
and dashes become ASCII, unknown characters such as emoji become `?`).

| Request | Parameters | Reply |
| --- | --- | --- |
| `POST /say` | body = the text (send `Content-Type: text/plain`), or `msg=`; `p=quiet\|normal\|urgent`, `t=` title, `from=` tag | `OK`; `400` with a hint when the text is empty |
| `GET\|POST /meter` | `id` (required, 15 chars), `v`, `max`, `label`, `note`, `state=running\|waiting\|done\|failed`; `v=-1` removes | `OK`; `400` with the reason; `404` removing an unknown id |
| `POST /ask` | `q` (required), `a` (default YES), `b` (default NO), `t` seconds (default 120, 5..3600), `tilt=0` (only a tap answers; default `1`) | `{"id":7}`; `409` while another question is pending |
| `GET /answer` | `id` | `{"state":"pending\|answered\|expired","answer":"YES","side":0}`; `404` for an id that is not the current question |
| `GET /status` | | JSON: unread, waiting, view, dnd, clock, log, meters, ask |
| `GET /debug` | | text: accelerometer, flip state, RSSI, heap, uptime, reconnects, IMU rate, clock, speaker, log |
| `GET /` | | a small HTML form that posts `msg=` |

- **Why `text/plain`:** the pinned Arduino-ESP32 2.0.9 web server throws away a
  form-encoded body that has no `=`, so `curl -d hello` arrives empty. Use
  `curl -H 'Content-Type: text/plain' --data-binary 'hello' rsvp-bar.local/say`
  or `curl -d msg=hello rsvp-bar.local/say`.
  A body with no `Content-Type` at all that holds `msg=` (raw sockets, some
  HTTP libraries) is decoded as a form, with its `p=` / `t=` / `from=`.
- **Limits:** bodies over 2048 bytes get `413`; text 500 characters, title 32,
  label 15, note 40, question 60 (wraps onto two lines past about 45), option 12.
- **Priorities:** `quiet` goes to the history only (it still counts in
  `N NEW`). `normal` chimes (at most once per 10 s) and shows a card; four or
  more within 10 s fold into `N NEW` with no card. `urgent` plays three rising
  notes, shows an inverted pulsing card and re-beeps every 60 s for at most 5
  minutes; it stays until tapped.
- **Meters:** at most 5 lanes. A sixth evicts a done lane first, then the
  least recently updated running lane, then the oldest failed, then the oldest
  waiting one. With `v` and `max` a lane shows `28% - 41M LEFT`; with only
  `state` it shows the state and how long (`RUNNING 12:05`, then `RUNNING 1H`).
  `v >= max` or `state=done` plays the success cue; `state=failed` the error
  cue. Either also posts a quiet history line titled `METER`:
  `TRAIN DONE IN 1H 12M`, `TRAIN FAILED - <note>` (or `- AFTER 3M`).
  A running lane with no update goes grey after 10 minutes, posts one quiet
  `<LABEL> STALLED` line after 15, and is removed after an hour, so a long job
  must repeat `state=running` every few minutes (`bar run` does). A waiting
  lane never goes grey or stalls (it is waiting for you); it is removed after
  4 hours of silence. Entering `waiting` after at least a minute of running
  chimes. Done lanes stay 10 minutes; failed lanes stay until the meter
  screen is tapped.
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

### Coding agents (Claude Code hooks)

`bar hook` reads a hook's JSON on stdin and keeps one lane per project, named
after the working directory (letters, digits, `_` and `-`, 15 characters;
`BAR_HOOK_ID` overrides it). `UserPromptSubmit` -> running `WORKING`;
`Notification` -> waiting `NEEDS YOU`; `Stop` -> waiting `YOUR TURN`;
`SessionEnd` -> the lane is removed. `PreToolUse` / `PostToolUse` -> running
`WORKING` again, but only when the lane is not running (a permission prompt
answered in the terminal left it `NEEDS YOU`, and the `YOUR TURN` chime needs
a running -> waiting change) or every 4 minutes as a heartbeat, so a long turn
is never greyed, reported `STALLED` or dropped; most tool calls send nothing.
What was last sent is remembered in `$TMPDIR/bar-hook-<ID>`. (The spec maps
every other event to nothing; the tool events are the one deliberate
addition.) `PermissionRequest` asks on the bar (`<ID>: <TOOL>?`, `ALLOW` /
`DENY`, 30 s, tap only: it sends `tilt=0`, so a bump or a pick-up that dips
one end can never allow a tool call): a tap prints the matching
`hookSpecificOutput.decision` JSON;
no answer prints nothing and the terminal asks as usual. It always exits 0,
every request is capped at 2 s, and it never posts a desktop notification
(an unreachable bar would otherwise notify on every permission question).

```json
{ "hooks": {
  "UserPromptSubmit": [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "Notification":     [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "Stop":             [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "SessionEnd":       [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "PreToolUse":       [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "PostToolUse":      [ { "hooks": [ { "type": "command", "command": "/path/to/tools/barpush.sh hook" } ] } ],
  "PermissionRequest": [ { "matcher": "Bash", "hooks": [
    { "type": "command", "command": "/path/to/tools/barpush.sh hook", "timeout": 45 } ] } ]
} }
```

Leave `PermissionRequest` out if a question on the bar for every Bash call is
too much; the others only move the lane. Check what it sends with
`printf '{"hook_event_name":"Stop","cwd":"/x/rsvpnano"}' | barpush.sh --dry-run hook`.

### Snippets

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
  the screen (+1 / -1), learned the first time the bar lies flat and still
  for 5 s with the Pager open, once a tap on the screen made lying flat the
  same way up has shown which side is up. Without that tap nothing is learned,
  so a bar left face-down can never learn the wrong side. `Face-down: learn
  again` in the list forgets it. The footer asks `LAY ME FLAT, SCREEN UP, AND
  TAP` (the v1 prompt) rather than the v2 spec's `LAY ME FLAT TO LEARN
  FACE-DOWN`: that wording does not say which side is up, and learning now
  needs the tap. Preference `lab_boot` = `pager` is the
  `Auto-start` row. Tilt direction uses `lab_xflip` from Lab > Motion check.

## First-flash checklist

Owner-run: none of this has been done on a device yet.

1. **Lab > Motion check** first: make the dot roll to the low end (tap once if
   it climbs). The Pager's tilt-to-answer uses the same setting.
2. Open the Pager. Expect `CONNECTING` with dots, then the idle screen with
   name and IP. From a computer: `curl http://<ip>/debug` (then try
   `rsvp-bar.local`).
3. Lay it flat on the desk, screen up, tap the screen once and leave it for
   5 s; `/debug flip_z_sign` then shows `1` or `-1`, and the footer stops
   saying `LAY ME FLAT, SCREEN UP, AND TAP`. Face-down for 5 s without a tap
   must leave it unset.
4. `bar say hi` -> chime and card; leave it 45 s -> it folds into `1 NEW`.
   `bar say the nightly build finished without any errors today` -> card with
   `TAP TO READ - N MORE WORDS`; tap or pick up -> word replay.
5. Lay it face-down -> backlight off within about half a second; send two
   messages; turn it over -> chime, `2 NEW`.
6. A dozen asks plus a 30-minute lane: `bar ask "TEST?" LEFT RIGHT; echo $?`,
   answered by tap and by tilt, twelve times, while
   `bar run -i long -- sleep 1800` runs. Every question must appear and the
   lane must stay (both once vanished at random on a clock mix-up that host
   tests could not see). Try a 60-character question: two lines, clear of the
   countdown.
7. `bar run -- sleep 5` -> lane, success cue, a `METER` line in the list.
   `bar run -- false` -> error cue; the lane stays until the screen is tapped.
8. Wire the hooks above, run an agent turn: the lane shows `WORKING`, then
   `YOUR TURN`.
9. Switch the router off for a minute: `OFFLINE` appears once the radio
   notices (several seconds), it comes back by itself (see `reconnects` in
   `/debug`), and `rsvp-bar.local` resolves again.
10. Check `/debug`: `tiny_font_table: ok`, `imu_rate_hz` well above 50, and
    write down `heap_min_free` after a flood of requests (it should stay level).

## Tuning (all in `src/lab/pager/core/PagerTuning.h`, "TUNE ON DEVICE")

Sounds are the shared Lab cue palette (`lab/core/Cues.h`); the tap guard
(300 ms) is `lab::core::TapGuard`'s.

| Symptom | Constant | Default |
| --- | --- | --- |
| a knock on the desk starts the replay | raise `kRaiseG` or `kRaiseHoldMs` | 0.25 g, 80 ms |
| picking it up does nothing | lower `kRaiseG` / `kRaiseHoldMs` | |
| goes dark when merely tilted / never goes dark | `kFlipThresholdG`, `kFlipHoldMs` (and re-learn `pg_zsign`: `Face-down: learn again` in the list) | 0.75 g, 400 ms |
| flickers between dark and lit at an angle | widen the gap between `kFlipThresholdG` and `kFlipExitG` | 0.75 / 0.50 |
| never learns face-down on a flat desk | tap the screen while it lies flat; then lower `kZCalibrateMinG` or `kZLearnMs` | 0.80 g, 5 s |
| tilt answers too eagerly / not at all | `kTiltAnswerG`, `kTiltAnswerHoldMs`, `kTiltLevelG` | 0.35 g, 500 ms, 0.15 g |
| tilt picks the wrong side | flip the axis in Lab > Motion check | |
| chimes too often / too rarely | `kChimeMinGapMs`, `kUrgentChimeMinGapMs` | 10 s, 3 s |
| bursts fold too early / too late | `kBurstCount`, `kBurstWindowMs` | 4 in 10 s |
| urgent nags too long | `kUrgentRebeepMs`, `kUrgentMaxMs` | 60 s, 300 s |
| cards fold before anyone looks / sit too long | `kCardFoldMs` | 45 s |
| idle screen too dark / dims too soon | `kIdleDimPercent`, `kIdleDimAfterMs` | 8%, 20 s |
| slow to notice Wi-Fi came back | `kReconnectAfterMs` | 10 s |
| running lanes go grey / alert / vanish too soon | `kMeterStaleMs`, `kStallAlertMs`, `kMeterAbandonMs` (keep `RUN_HEARTBEAT_S` in `barpush.sh` well below the first) | 10 min, 15 min, 60 min |
| done lanes linger / forgotten waiting lanes stay | `kMeterFinishedLingerMs`, `kWaitingAbandonMs` | 10 min, 4 h |
| an agent chimes for every quick turn | raise `kWaitChimeMinRunMs` | 60 s |
| `NO MOTION SENSOR` flashes up although the sensor works | raise `kImuLostMs` | 3 s |
| screen updates feel choppy, or requests feel slow during floods | `kMinRenderGapMs`, `kMeterRedrawMs` | 100 ms, 250 ms |
| the expired question vanishes too fast | `kAskExpiredMs` | 1.5 s |

## Known limits

- The web server reads a whole request before any handler runs. A client that
  announces a body and then stalls can hold the main loop for up to 5 s
  (the library's `HTTP_MAX_POST_WAIT`), and the 413 for an oversized body is
  only sent after the body has been read.
- One question at a time; a second `/ask` gets `409`.
- History is the last 20 messages. The list's `Do not disturb` is per session.
- Form bodies are decoded by the web server itself; the Pager's own URL
  decoder (`core/UrlCodec`) was deleted as dead code.
- Below 10% battery the Pager will not stay open, even on USB power: the
  firmware does not tell a mode whether it is charging.
- Ages (`2M AGO`) for messages from an earlier session need a set clock; the
  Pager sets it from the network once per session when it can.
- Durations use the 32-bit `millis()` clock: spans up to ~49.7 days are
  right; a stamp older than that wraps (a chime gap or a dim timer may then
  read wrong once). A stamp up to ~65 s in the future counts as "now".
