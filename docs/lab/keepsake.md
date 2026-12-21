# Keepsakes: shake to keep a sentence

Status: built, compiles for both bar-board revisions, host-tested. **Nothing
here has run on hardware yet**: do the [tuning pass](#tuning-pass-first-flash)
before trusting it.

Highlights for a one-word-at-a-time reader. When a sentence lands, give the bar
a quick shake (or, on a stand, knock twice next to it). The sentence is saved to
the SD card with its book, chapter, position and date, and the reader replays
it so you can see what was kept. A second shake swaps to the sentence before;
a third one undoes the keep.

Framework contract: [../lab-modes.md](../lab-modes.md). Code: `src/lab/keepsake/`
(Arduino-free logic in `core/`, tested by `test/test_lab_keepsake/`).

## Using it

### While reading (no menu, always on)

| You do | It does |
|---|---|
| Shake the bar, 4 quick swings | Keeps the sentence, Confirm cue, replays it, footer says `KEPT - SHAKE AGAIN FOR PREVIOUS` for 3 s |
| Shake again within 3 s | Swaps the keep to the sentence before it (Confirm cue), replays that, `KEPT THE ONE BEFORE - SHAKE TO UNDO`; the 3 s start again |
| Shake a third time within those 3 s | Undo: nothing is written, Tick cue, `NOT KEPT`, no replay |
| Knock twice on the desk or stand (bar untouched and still for 2 s) | Same as a shake (the notes say `KNOCK`) |

- It listens only while the reader is playing, or paused with a button or
  touch in the last 10 s. A device paused in a bag goes deaf.
- Paused for a second or more (or parked on a sentence's last word by
  "Pause mode: Sentence"), the sentence around the current word is kept.
  Nothing moves or replays, so the footer names it: `KEPT: FIRST WORDS ...`
  (`KEPT INSTEAD: ...` after a second shake).
- Lifting your thumb and shaking within a second (`kPauseToGestureMs`) still
  counts as a reaction to what was playing: the sentence is picked as if the
  reader had not stopped, from the moment it stopped.
- The keep is written to the card when the 3 s swap window closes, or at once
  when you leave the reader (menu, standby, power off). A second shake that
  is already under way when the window ends holds the write back for up to
  `kSwapGraceMs` (0.8 s).
- One long shake is one keep: stop for a third of a second, then shake again
  to swap. The rest (`RestGate`, under 0.6 g for 300 ms) is the only dead
  time; the shake and knock detectors have none of their own.
- **Cues** (Keep sound, `ks_snd`; `lab::sound` palette at Lab Volume): Confirm
  for a keep and a swap, Tick for an undo, Refused when a keep is turned down
  (`ALREADY KEPT`, `TOO MANY KEEPS`, `DEMO TEXT`, `NO EARLIER SENTENCE`,
  `NOTHING TO KEEP HERE`), Error when the write fails. With no speaker the
  deck header says `NO SPEAKER - WATCH THE NOTE`. The reader-side cue
  blocks while it plays, so playing, every cue is followed by a restart of
  the current word's time (the KEPT replay, or the word on screen when
  nothing moves): the reader never skips words to catch up.

Footer notes you may see instead (problems are in the accent colour and stay
2.5 s, `ui::kProblemNoteMs`; the rest are ink for 1.2 s):

| Note | Meaning |
|---|---|
| `ALREADY KEPT` | same book and sentence as one of the last 4 keeps; nothing written |
| `NOT SAVED - DEMO TEXT` | the built-in demo text is loaded, not a book |
| `NO SD CARD` | no card; nothing written |
| `TOO MANY KEEPS - WAIT A MINUTE` | more than 3 keeps in a minute: further ones are dropped for 60 s |
| `NO EARLIER SENTENCE` | second shake at the first sentence of the book: the first keep stands, and the note stays up for a fresh 3 s window, until it is written (a third shake still undoes it) |
| `KEEP NOT SAVED - SD CARD ERROR` | the card refused the write (details on Serial, `[keepsake]`) |
| `KEPT - MARKDOWN FILE NOT WRITTEN` | the keep is in the index, the `.md` export failed |
| `LAST KEEP NOT SAVED - ...` / `LAST KEEP: MARKDOWN FILE NOT WRITTEN` | the keep was written while you were leaving the reader and it failed; shown the next time the reader or the deck opens |
| `NOTHING TO KEEP HERE` | no sentence around the word |
| `KEEP FAILED - OUT OF MEMORY` | the keep buffers could not be allocated |
| `NO MOTION SENSOR - SHAKE TO KEEP OFF` | IMU not found (once per boot) |
| `MOTION SENSOR STOPPED - SHAKE TO KEEP OFF` | IMU stopped answering for 3 s |

### The deck (Lab > Keepsakes)

One quote per card, newest first, then imported quotes. Header: `KEEPSAKES`
and, on the right, the battery, or a warning: `NO MOTION SENSOR - CAPTURE OFF`
and `NO SPEAKER - WATCH THE NOTE` (accent, taking turns every 4 s when both
apply), or `CAPTURE OFF` (dim, Shake to keep switched off). Footer: title,
chapter, percent and date on the left (the title is shortened first, then the
date dropped), `7/31` on the right.

| Gesture | Does |
|---|---|
| Swipe left / right | next / previous card (wraps) |
| Swipe up / down | options: Shake to keep, Knock to keep, Keep sound, Back |
| Tap | open the book at that sentence, paused (`OPENING BOOK` while it loads) |
| Hold 0.8 s | an accent meter fills along the bottom from 0.2 s; then the quote dims and `TAP TO DELETE - SWIPE TO CANCEL` (gone by itself after 6 s); after the tap, `DELETED` |
| BOOT / PWR | options: back to the deck; deck: Lab list / main menu |

- **Card fit by area.** The quote is fitted into the 120 px body
  (`kCardAreaHeight`) at the largest of 60/48/38/30 percent whose lines fit
  both the width and the height: 3 lines at 60%, 4 at 38%, 5 at 30% with the
  reader serif. Cards show up to 60 words (`kCardMaxWords`); `...` is added
  only when even 30% overflows (`core/CardLayout`, host-tested).
- **Jump and return.** Before a tap opens a book, a return point is stored
  (one preferences blob, `ks_ret`): the book, word and percent you were on,
  the keep's book with its saved place, and the keep's word. A new jump
  overwrites it. The deck's first card then reads `BACK TO MY PLACE`,
  `<TITLE> - 37%`, `TAP TO GO BACK - HOLD TO FORGET`. Tapping it:
  1. puts the keep's book back to its old place, silently, only if it is
     another book and you have not read on in it (still within
     `kReturnNearWords`, 2000 words, of the keep);
  2. reopens your book at the stored word;
  3. forgets the point.
  If your book cannot be opened the point is kept and the footer says
  `BOOK NOT FOUND - HOLD TO FORGET` (or `BOOK CHANGED`); nothing is rolled
  back. Hold the card and tap to forget it (`FORGOTTEN`).
- `BOOK NOT FOUND` / `BOOK CHANGED - NOTHING MOVED`: the file is gone, or the
  word at the stored position is no longer the first word of the quote. The
  return point is put back as it was (or removed, if there was none).
- Imported quotes cannot be deleted or opened; a tap says
  `IMPORTED QUOTE - NO BOOK TO OPEN`, a hold `IMPORTED QUOTE - EDIT QUOTES.TXT`.
- **Shake to keep is the master switch** (`ks_on`). Toggling Knock while it is
  off says `NEEDS SHAKE TO KEEP`; a switch that cannot be saved says
  `NOT SAVED - STORAGE ERROR`. Toggles need a deliberate tap.
- Empty deck: `NOTHING KEPT YET` / `SHAKE WHILE READING TO KEEP A SENTENCE` /
  `SWIPE UP OR DOWN FOR OPTIONS`, with `ON A STAND: KNOCK TWICE` in the footer
  when knocking can work.
- No card, an unreadable index or no memory: a notice (`NO SD CARD`,
  `STORAGE ERROR`, `OUT OF MEMORY`); a tap or BOOT goes to the Lab list.
- The first time the deck opens with keeps, the footer says once
  `SCREENSAVER > QUOTES SHOWS YOUR KEEPS` (`ks_tip`).

### Getting keeps off the device

Export over Wi-Fi. With Companion Sync on, `GET /api/keepsakes` streams
every `/keepsakes/*.md` as one Markdown file (read-only; `503 no sd card`
without a card, an empty `200` when there are no keeps yet). The sync page
links it as "Keepsakes (Markdown)".

```
curl http://<device-ip>/api/keepsakes > keeps.md
```

### Quotes screensaver

Settings > Display > Screensaver > Quotes. One of your quotes (25 words or
fewer), dim and still, a new one every 5 minutes, shuffled without repeats.
With no card or no short quotes it falls back to Life.

## On the SD card

```
/keepsakes/index.tsv     source of truth, one keep per line:
                         epoch<TAB>bookPath<TAB>title<TAB>chapter<TAB>wordIndex<TAB>percent<TAB>text
/keepsakes/<title>.md    the same keeps as Markdown blockquotes, one file per book
/keepsakes/quotes.txt    optional, yours: one quote per line, optional " -- source" at the end
```

- `epoch` is UTC seconds, or `0` when the clock was never set (no date is
  shown; set it with Lab > Set clock).
- Tabs and newlines are stripped from every text field. `bookPath` is stored
  byte for byte (a jump looks the book up by it); a path that cannot be stored
  exactly is left empty and the card says `NO BOOK STORED WITH THIS KEEP`.
- **Encodings.** `index.tsv` is the device's own file: title, chapter and text
  are in the reader's one-byte storage encoding (`src/text/LatinText.h`), so
  the first word compares exactly on a jump. It is not UTF-8; accented letters
  look wrong in an editor. The `.md` files are UTF-8. `quotes.txt` is read as
  UTF-8 and converted the way book text is (curly quotes and dashes become
  plain ones; characters the fonts lack are dropped).
- The last line of `quotes.txt` counts with or without a final newline. In
  `index.tsv` a line counts only with its newline (see power loss below).
- Deleting a keep rewrites the index through `index.tmp` and then **rebuilds**
  that book's `.md` from the index, so a deleted quote does not survive in the
  export. You can delete any `.md` at any time; it is recreated on the next
  keep for that book (from that keep on) or rebuilt in full on the next delete.
- A last line cut short by a power loss is ignored and removed on the next keep.
- The deck shows the newest 500 keeps and the first 200 lines of `quotes.txt`;
  the files themselves are not limited.
- Sentences longer than 80 words are stored as 40 words either side of the
  word you shook on, with `...` at the cut ends.

## Preference keys

| Key | Type | Default | Meaning |
|---|---|---|---|
| `ks_on` | bool | true | capture while reading (master switch) |
| `ks_knock` | bool | true | double knock also keeps |
| `ks_snd` | bool | true | Keep sound: the cues |
| `ks_ret` | bytes | none | the return point (`core/ReturnPoint.h`, versioned; a blob of another size or version is ignored). The older `ks_o_path`, `ks_o_idx`, `ks_d_path`, `ks_d_idx`, `ks_j_idx` keys are removed on the first save or clear |
| `ks_tip` | bool | false | the one-time screensaver tip has been shown |

## Tuning pass (first flash)

Every constant is in `src/lab/keepsake/core/KeepsakeTuning.h`. Do Lab > Motion
check first (see `docs/lab-modes.md`); its HP bar has a tick at 1.2 g, the
shake threshold used here. After changing a constant run
`pio test -e native_test`: the walking, jogging, set-down and knock cases run
against the shipped values (the tests check behaviour, not the numbers).

1. **Shake while seated.** Read at your usual WPM and keep ten sentences.
   - Shakes missed: lower `kShake` peak (1.2 g) toward 1.0, or crossings 4 to 3.
   - Needs an uncomfortably fast wrist: widen the gap, `maxGapMs` 140 to 160.
     Do not go past about 165 ms: jogging (3 Hz, 167 ms swings) starts to pass.
2. **Shake while walking.** Walk briskly for two minutes with the reader
   playing (lock play with a double tap) and do not shake it.
   - Any keep is a false positive: raise the peak, or narrow `maxGapMs`.
   - The burst rule (`kBurstMaxKeeps` 3 per `kBurstWindowMs`) is the backstop,
     not the fix: each false keep still replays a sentence.
3. **Knock on your stand.** Lock play, hands off, knock twice on the desk.
   - Nothing happens: watch Motion check's HP reading while knocking. If the
     peaks stay under 0.5 g lower `kKnockPeakG`; a soft desk mat or a heavy
     stand may need 0.25. The accelerometer's low-pass filter (about 17 Hz)
     flattens sharp knocks, so expect lower numbers than a shake.
   - A knock is: activity over the quiet level (`kKnockQuietG`) that reaches
     `kKnockPeakG` at some sample, lasts at most `kKnockMaxWidthMs` and then
     stays quiet for `kKnockSettleMs` (40 ms). The rise may take several
     samples and the ring-down may dip and come back; both are host-tested.
   - Each rejected knock candidate prints one Serial line,
     `[keepsake] knock rejected: <REASON>`:

     | Reason | Symptom | Constant |
     |---|---|---|
     | `TOO WIDE` | the stand rings, or it was a shove | `kKnockMaxWidthMs` (60 ms) |
     | `TOO SOFT` | knocks too gentle for the stand | `kKnockPeakG` (0.5 g) |
     | `GAP SHORT` | the two knocks came faster than allowed | `kKnockGapMinMs` (150 ms) |
     | `GAP LONG` | a single knock, or a slow pair | `kKnockGapMaxMs` (400 ms) |
     | `THIRD KNOCK` | a third knock right after the pair | `kKnockQuietMs` (200 ms) |
     | `NO QUIET AFTER` | the desk kept moving after the pair | `kKnockQuietMs`, `kKnockQuietG` (0.12 g) |
     | `NO QUIET BEFORE` | the knock came out of other activity | `kKnockQuietMs`, `kKnockQuietG` |
     | `NOT STILL` | the bar moved within the last 2 s | `kStandStillMs` (2 s), `kStandStillToleranceG` (0.05 g) |
   - Keeps when you only put a cup down: raise `kKnockPeakG` or `kKnockQuietMs`.
   - Tapping the glass must never keep (`kKnockInputGuardMs`).
4. **Does the kept sentence match what you meant?** At your usual WPM, shake as
   a sentence ends and check the replay.
   - It keeps the sentence *after* the one you meant: raise `kKeepReactionMs`
     (350 ms) or `kNewSentenceGraceWords` (3).
   - It keeps the one *before*: lower them, or `kNewSentenceGraceMs` (600 ms).
   - Either way a second shake corrects it; tune so that is rarely needed.
   - The second shake is ignored (Serial: `gesture ignored: the bar has not
     come to rest`): the hand did not stop between the two. Lower `kRestMs`
     (300 ms) or raise `kRestLevelG` (0.6 g).
   - The second shake starts a *new* keep instead of swapping: it finished
     after the window. Raise `kSwapWindowMs` (3 s) or `kSwapGraceMs` (0.8 s).
   - Thumb off, then shake keeps the wrong sentence: `kPauseToGestureMs` (1 s)
     is how long after playback stops a shake still refers to it.
5. **Look and feel.** Card text size (`kCardScalePercents`, `kCardAreaHeight`),
   screensaver brightness (`kFaceTextAlpha`), cues on or off (`ks_snd`; they
   play at Lab Volume).

## Red-team mitigations (where each one lives)

| Failure | Mitigation | Code |
|---|---|---|
| Wrong sentence: the shake lags the eye | anchor on shake **onset** minus 350 ms, plus the new-sentence rule | `core/SentencePicker` |
| No way to know or fix what was kept | the replay is the confirmation (paused: the note names the sentence); a second shake swaps to the previous sentence, a third undoes | `KeepsakeCapture`, `keptNote`, `core/SwapWindow` |
| The correcting shake is not heard, or lands after the window | no detector dead time, only the rest; window timed from the replay; a shake in progress holds the write | `core/KeepGestures` |
| Thumb lifted before the shake: paused rule picks the next sentence | a gesture within 1 s of playback stopping follows the playing rule | `gestureFollowsPlayback` |
| Fires in a bag or pocket | armed only while playing or within 10 s of an input; a keep is not an input | `KeepGuard::armed` |
| Walking and jogging trigger it | 4 alternating swings over 1.2 g, 50-140 ms apart: gaits fail the gap test at any strength | `kShake`, host tests |
| Runaway repeated keeps | more than 3 a minute locks capture out for a minute; duplicates write nothing | `KeepGuard` |
| One long shake reads as keep + swap | after a keep the bar must rest (under 0.6 g for 300 ms) before another gesture counts | `RestGate`, `core/KeepGestures` |
| Cannot shake a bar on a stand | double knock, only when the bar has been still for 2 s | `core/KnockDetector` |
| Double tap on the glass reads as a knock | a knock pair with any button or touch around it is ignored | `kKnockInputGuardMs` |
| Finger on the glass scrubs during a shake | `cancelTouch()` first | `KeepsakeCapture::onGesture` |
| Replay skips its first words | `seekAndReplay` restarts word timing; the cue plays before it; timing is restarted again after the SD write | `KeepsakeCapture`, `flushPending` |
| Unbounded sentence scan stalls the reader | at most 80 words examined each way | `sentenceAround`, host test |
| Deleted quote survives in the Markdown | the `.md` is regenerated from the index | `KeepsakeStore::remove` |
| Power loss corrupts the index | line counts only with its newline; append repairs a cut tail; delete goes through `index.tmp` with recovery | `LineReader`, `KeepsakeStore` |
| File handle held across USB transfer or sleep | every operation is open-work-close | `KeepsakeStore` |
| Jump loses your place | return point stored before the jump, in preferences | `core/ReturnPoint`, `KeepsakeMode` |
| A stale return point rewinds a book you have read on in | the other book is only put back while it is within 2000 words of where the jump left it | `returnRestoresDest` |
| Accented and Czech/Hungarian letters lost or garbled | storage bytes kept in the index; Markdown converted to UTF-8; `quotes.txt` converted from UTF-8 | `core/StorageText`, `KeepsakeStore` |
| A failed write on leaving the reader goes unseen | held and shown by the next reader or deck screen | `KeepsakeStore::noteUnreported` |
| Jump into an edited book lands on the wrong text | the word at the stored position must be the quote's first word | `openBookAt(..., firstWord, ...)` |
| Accidental delete | hold, then a quick tap; the prompt times out; lifting the holding finger is not the tap | `KeepsakeMode` |
| Screensaver distracting or unreadable | static, dim, one quote per 5 minutes, no SD access after `begin()` | `KeepsakeFace` |
| Deck and screensaver empty on day one | `quotes.txt` | `KeepsakeStore` |

## Known limits

- The accelerometer is polled from the main loop, which stalls for 20-35 ms on
  every word drawn. Shake detection tolerates 40 ms holes (host-tested). A
  knock that falls entirely inside a hole is missed; knock again.
- A knock needs the screen and buttons untouched, so it does not work with
  hold-to-play. Lock play (double tap) first.
- The SD write at the end of the swap window stalls the reader for a moment;
  word timing is restarted afterwards so no word is skipped, but the word on
  screen stays a little longer.
- Duplicate detection remembers the last 4 keeps since boot, not the whole
  index.
- "Read on since the jump" is judged by distance (2000 words), not by time:
  reading less than that in the opened book and returning still rewinds it,
  which is what a peek wants. A jump from inside a peek (deck, another keep,
  without going back) stores the peeked book as the new origin. A failed-write note held for the next screen is
  lost if the device powers off first (it is on Serial).
- `.md` files written before the UTF-8 change hold storage bytes for accented
  letters; delete the file and it is rebuilt in UTF-8 on the next delete, or
  continues in UTF-8 from the next keep.
- Two books whose titles reduce to the same file name share one `.md`.
- There is no daylight-saving rule: dates use the Lab time zone as set.
