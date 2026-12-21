# Lab style guide

640 x 172 landscape canvas, bar board. Every number below is a constant in `src/lab/ui/LabUi.h`
(`lab::ui`); never retype one. Strings: `src/lab/ui/LabText.h`. Formats: `src/lab/core/LabFormat.h`.
Sounds: `src/lab/core/Cues.h`. Tap guard: `src/lab/core/TouchGesture.h`.

## 0. One product

The reader is the reference. A Lab screen is one of three kinds:
- **Menu screen**: `lab::ListMenu`, drawn by `DisplayManager::renderMenu`.
- **Canvas screen**: header, body and footer on the grid below.
- **Immersive screen** (the Rainstick tube, the Bar Crawl lane, Light Brush armed, Pager dark, card and replay): it may drop the header and footer, but any text it shows goes in the header slot or the footer slot, never at its own y.

## 1. Grid (the reader chrome values from `waveshare_lcd_349/BoardConfig.h`)

- Side margin `kMarginX` = 12. Bar Crawl, held by the thumbs, keeps text inside `kThumbInsetX` = 60; its graphics stay full-bleed.
- Header: band y 0..26, text top `kHeaderTextY` = 8, the battery badge's row, so the badge never jumps.
- Body: y 26..146 (120 px). Scale-2 rows on `kRowPitch` = 22 at y 30, 52, 74, 96, 118 (`bodyRowY(n)`). Five rows at most.
- Footer: band y 146..172, text top `kFooterTextY` = 150 (the reader footer row, 172 - 14 - 8).
- Notice layout: headline at y 46 (scale 3), detail at y 92, action at y 118 (scale 2), each centred.
- Line widths at the 12 px margin: 51 characters at scale 2, 34 at scale 3, 25 at scale 4; inside the thumb inset 43, 28 and 21. Shared strings stay at 43 or fewer so they fit everywhere. The helpers cut overflowing text with "...".
- Separators: two spaces between fields (`RUN 41.2 S  BEST 39.8`), ` - ` between clauses.

## 2. Fonts and type scale

- Tiny 5x7 bitmap: `canvasTinyText(text, x, y, color, scale)`. Advance 6 x scale px, glyphs 7 x scale px tall. Lower case renders as caps, so write canvas strings in caps. Never scale 1.
  - Scale 4 (28 px), display: a game title or one hero number. One per screen at most.
  - Scale 3 (21 px), headline: notice and result headlines.
  - Scale 2 (14 px), body/UI: header, footer, hints, labels and rows.
  - Scales 5..17: only a single word or number that fills the body (Pager card, ASK, "5 NEW"). 17 is the largest that fits the 120 px body.
- Tiny glyph set, exactly: `A-Z 0-9 space ! " # % & ( ) * + , - . / : ; ? < > _`. Anything else draws "?". Banned: `' = @ [ ] | $ ^ ~ { } \`. (The font has an apostrophe, but the house style bans it.) `static_assert(lab::core::tinyTextOk(s))` checks a literal (`core/TinyText.h`: glyph set and 43 characters).
- Reader serif: `canvasSerifText(text, x, y, color, scalePercent)` follows the user's ReaderTypeface. Use it for book and user text (quotes, message bodies) and for one hero number. Percents: 30, 38, 48, 60, or 100 for a hero number. Mixed case is fine. Never switch font in the middle of a message.
- Menu rows stay "Label: Value" in source; renderMenu draws them in caps at x 28. Leave that grid alone.

## 3. Header and footer (`ui::header` / `ui::footer`)

- Header left: the mode name or its context ("PAGER", "MOTION CHECK", "2/5"), dim, scale 2, at x 12.
- Header right: the mode's status (link dot, DND, DAILY or PRACTICE, IMU OK) in dim, ink or accent. With no status, `header()` draws the battery label in themeFooter exactly where renderMenu puts it, so a mode that names itself shows the same corner on its menu and on its canvas.
- A game title screen may instead centre its name at scale 4 at y 8.
- Footer left: a hint in dim, written "<GESTURE> TO <VERB>", or passive metadata (title, date, source) in themeFooter, as the reader footer does. Footer right: a counter or age ("7/31", "2M AGO") in dim.
- `ui::footerNote` replaces the whole footer row with centred text. Confirmation: ink, `kNoteMs` = 1200. Problem: accent, `kProblemNoteMs` = 2500. A note about an open window lasts as long as the window (Keepsake KEPT stays up for the 3 s swap window). Reader-side notes (`showFooterNote`) render in ink, or in accent when `urgent` (a problem).

## 4. Palette (theme getters only; `blend()` for tints)

| Role | Getter | dark / light / night | Use |
|---|---|---|---|
| Background | themeBackground | 0x0000 / 0xFFFF / 0x0000 | |
| Ink | themeWord | 0xFFFF / 0x0000 / 0xFCE0 | content, live values, the one primary action line |
| Dim | themeDim | 0x8410 / 0x6B4D / night ink at 92 | hints, labels, rules, ticks, outlines |
| Footer | themeFooter | 0x528A / 0x5ACB / night ink at 132 | passive metadata and the battery label only; never feedback |
| Accent | themeFocus | 0xF800 / 0xF800 / 0xFA80 | the one thing to look at now: selected row, live marker, urgent or destructive prompt, problem |

- Problems always carry words ("NO ...", "... FAILED"). Destructive prompts always read "TAP TO <VERB> - SWIPE TO CANCEL". Red never carries meaning alone and is never decoration (Rainstick peg flashes are ink). Informational messages ("IMPORTED QUOTE - NO BOOK TO OPEN") are dim.
- Game hazards may use accent, since they are the thing to look at.
- Blend tiers through `display.blend(color, alpha)`: `kAlphaStrong` 200, `kAlphaMid` 130, `kAlphaFaint` 70. Stale, disabled or ghost: dim at mid (ink at mid on a dim field). Full-screen flash: ink at faint, at most 80 ms.
- The only literal colour allowed is 0x0000 for "panel off" (Light Brush armed, Pager dark).

## 5. Gestures and buttons

- Tap: the primary action on this screen. A tap that changes a stored setting, deletes, or starts a scored run must pass `core::isDeliberateTap`.
- Tap guard: every screen change calls `TapGuard::screenChanged()`; taps are ignored for `kTapGuardMs` = 300 afterwards.
- Taps act on release. The one documented exception: Bar Crawl pokes on `TouchStart` during a run (a stray contact costs only the poke cooldown, and a release-only poke was invisible under a resting thumb).
- Hold 800 ms (`kHoldMs`): a secondary or destructive command. While the finger is down show a 2 px accent meter at y 170 filling from 200 to 800 ms (`meter(d, 0, 170, 640, 2, f, focus)`). When the hold completes, show the accent footer prompt "TAP TO <VERB>" + `kCancelSuffix`; it expires after 6 s (`kConfirmTimeoutMs`). A continuous hold that manipulates something (the Rainstick dam) is fine. Exception: a destructive row inside a list (Pager `Clear all`). `renderMenu` owns the whole screen, so there is no canvas footer for the meter or the prompt: the first deliberate tap turns the row itself into "Tap to <verb> - swipe to cancel" (6 s, `kConfirmTimeoutMs`), a second deliberate tap does it, a swipe cancels.
- Vertical swipe: opens the mode's options or history list; inside a list it moves one row. It never steps a value in place (Bar Crawl sensitivity moves into an options list).
- Horizontal swipe: next or previous item.
- Tilt: continuous control, or "tilt that end down and hold 500 ms" for a choice, with visible progress.
- Shake, flick or knock: a discrete event. Answer within 100 ms with a cue AND something visible (a flash or a footer note), so the mode still works without a speaker.
- BOOT tap goes back one level: list to canvas, pause a live run, abort an armed sweep, otherwise the Lab list. PWR tap goes to the main menu; swallowed only during a live run. BOOT hold goes to standby; only Light Brush, while armed, may consume it. Exit copy is always `kBackToLab` "BOOT FOR LAB LIST".
- In-mode lists: real rows first, Back last. A list opens on its most-used real row (the newest message, the first option). "Label: Value" rows toggle on a deliberate tap. A status line is never a list row; it goes in the footer.

## 6. Sound (`lab::sound::cue(core::Cue)` at Lab Volume via the DAC; never `Board::Audio::beep`)

Sine unless noted; amplitude 0.5, urgent 0.8, tick 0.4.

| Cue | Notes | Meaning |
|---|---|---|
| Tick | 1800 Hz 30 ms | touch acknowledgement, menu move, abort |
| Confirm | 1319 Hz 90 ms | a choice registered, an answer sent, a keep; also the reader cue (max 120 ms) |
| Refused | square 330 Hz 60 ms | not allowed now (already kept, a tap while sand moves) |
| Chime | 880 Hz 90, 1319 Hz 150 | something arrived |
| Urgent | 880, 1175, 1568 Hz at 120, 120, 200 ms | needs attention now |
| Beat / Go | 880 Hz 80 ms / 1319 Hz 300 ms | countdown, volume test / start |
| Success / SuccessShort | 523, 659, 784, 1047 Hz at 80, 80, 80, 160 / the first three | a win |
| Done | 660 Hz 120, rest 80, 660 Hz 120 | a neutral end |
| Error | square 330 Hz 200, rest 40, square 247 Hz 320 | a failure (replaces the 220 Hz buzz and 300 Hz sine death) |

- Modes keep their own synths (Rainstick resonators, the Bar Crawl kill chirp) and may add a sound only for a meaning the palette lacks. Anything under 300 Hz is square: the speaker cannot play a low sine.
- One cue per event. Call `sound::clear()` before Tick and Confirm so feedback is never stale (clear drops only what was queued before it). The reader side uses `ReaderHookHost::cue`, which blocks.

## 7. Empty, degraded and fatal (`ui::notice`, `LabText.h`)

- Empty (nothing yet): notice layout. Ink headline saying what is missing ("NOTHING KEPT YET"), dim detail with the how ("SHAKE WHILE READING TO KEEP A SENTENCE"), dim action ("SWIPE UP OR DOWN FOR OPTIONS").
- Degraded (works without X) never blocks: one accent note in the footer or at header right, the canonical text + " - " + the consequence ("NO SPEAKER - WATCH THE FLASHES"). Rotate several every 4 s, silently. Every degraded state is visible: no log-only failures (a silent Keepsake capture cue is reported at the deck header).
- Fatal (cannot run): notice layout with an accent headline from the canonical set (`kNoMotionSensor`, `kNoSpeaker`, `kNoSdCard`, `kClockNotSet`, `kOutOfMemory`, `kStorageError`), a dim detail with the consequence and a dim action naming the fix or the exit (`kFixClock`, `kBackToLab`). Tap or BOOT returns to the Lab list. Only a failure in the middle of a session closes the mode by itself, after 2500 ms, with `kLeaving` in the detail.
- Formats (`core/LabFormat.h`): seconds "41.2 S", durations "45S" "2M" "3H", countdowns under an hour "M:SS", ages "NOW" "2M AGO", dates ISO "2026-12-20", percent "43%".

## 8. Motion and redraw: hard cuts are the house style

- Animation at most 30 fps (33 ms). Clocks, ages and heartbeats update at 1 Hz.
- Repaint and flush only the band that changed: `canvasFlushBand(0, 26)` for the header, `canvasFlushBand(146, 172)` for the footer. A full `canvasFlush` costs about 35 ms. LabUi helpers draw and never flush; the caller flushes.
- Timing: urgent pulse 500 ms half-period, "just chosen" blink 150 ms, flash one frame up to 80 ms. Urgent strobing stops after the mode's urgent window; the screen then holds steady.
- Any view left untouched for 20 s may dim to 8% backlight. A pick-up or touch restores it.
