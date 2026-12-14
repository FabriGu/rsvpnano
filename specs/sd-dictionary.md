# Spec: On-device SD dictionary (tap-a-word → definition)

Status: proposed. Target board: waveshare_esp32s3_touch_lcd_349_rev1 (8MB PSRAM, 16MB flash, FAT32 SD).

## Goal
While reading, look up the current RSVP word and show a short definition, fully offline, without making the firmware heavier at runtime. Exact word→definition lookup — not semantic search.

## Why not embeddings
Semantic/vector search is the wrong tool here. The reader already knows the exact word on screen, so this is a keyed lookup, not a similarity problem. Embeddings would need an on-device embedding model (heavy — defeats "not heavier") and return *similar* words, not *the* definition. Reverse lookup ("a word meaning X") is the only niche where embeddings help, and a reader doesn't need it. Rejected.

## Approach (chosen): binary search over a sorted text file on SD
Ship one preprocessed, sorted dictionary file on the SD card. Look words up with `look(1)`-style binary search over byte ranges — seek to the midpoint, snap forward to the next `\n`, compare headword, halve. No in-RAM index, no decompression, ~18 seeks for 155k entries.

- Entries: 155,327 (WordNet 3.1 / Open English WordNet). log2(155327) ≈ 17.2 → ≤18 SD random reads per lookup.
- Latency: ~2–5 ms per SPI SD random read × 18 ≈ 40–90 ms. Under the 200 ms target with margin.
- RAM: one small read buffer (a few KB). No PSRAM required. (PSRAM optional: cache the whole file's first-letter offset table to shave a few seeks — not needed for v1.)

### Data source & license
Open English WordNet, re-licensed **CC-BY 4.0** (fork of Princeton WordNet 3.1) — free to redistribute with attribution. Glosses are short, which suits the tiny screen. GCIDE (GPL, verbose) and Wiktionary (CC-BY-SA, huge, needs heavy parsing) are worse fits and rejected.
Attribution string ships in `/dict/LICENSE.txt` on the card and in an About line.

### On-disk layout (SD)
```
/dict/en.dict     sorted UTF-8, one line per headword:
                  "<headword>\t<pos1>. <def1>\x1f<pos2>. <def2>\x1f...\n"
                  senses joined by 0x1F (unit separator); headwords lowercased,
                  sorted by raw byte order (C locale)
/dict/en.exc      lemmatization exceptions: "<inflected>\t<lemma>\n" (from WordNet *.exc, merged)
/dict/LICENSE.txt CC-BY 4.0 attribution
```
All senses per headword are kept (user chose paging over senses). One line per headword still, so binary search is unchanged — the senses live in that line's value, split on 0x1F at display time and paged with left/right swipe. Estimated `en.dict` ≈ 15–25 MB (207k senses); `en.exc` ≈ few hundred KB. Both fit trivially on the card, independent of flash. A line-length cap (e.g. 4 KB) bounds the read buffer; overflow senses are truncated with an ellipsis.

**Critical:** the offline build must sort by the *same byte comparison* the device uses (plain unsigned-byte `memcmp` on lowercased ASCII/UTF-8). Sort order mismatch = broken binary search. This is the main correctness risk and gets a test.

### Lemmatization (Morphy-lite, on-device)
Reader hands us inflected forms ("running", "mice"). Resolve in this order, checking each candidate against `en.dict`:
1. Exact headword hit → done.
2. Exception list `en.exc` hit → use lemma.
3. Suffix detachment rules (POS-agnostic superset): `-s`, `-es`, `-ies`→`y`, `-ed`, `-ing`(+ double-consonant / `+e`), `-er`, `-est`. Try each; first candidate found in dict wins.
4. None found → "No definition."
~100 lines of C++, no model.

### Offline build tool
`tools/build_dictionary.py` (stdlib only, matches existing converter style): parse OEWN → emit `en.dict` + `en.exc`, lowercased, byte-sorted. One runnable self-check: assert the output is byte-sorted and that a known inflected word ("mice") resolves via `en.exc`.

## Gesture integration
Trigger: **swipe down from the top edge** — repurposed from opening the Main menu. Per the owner's decision, the top-edge Main-menu-open gesture is removed and reassigned to dictionary lookup of the current word. The Main menu stays reachable via the **power button** (`toggleMenuFromPowerButton`), so nothing is lost. Edit points: `handleTopEdgeMenuSwipe` (`App.cpp:~2153/2172`) — replace the `openMainMenu` call with `defineCurrentWord`; leave the bottom-edge swipe-up → Quick Settings untouched.

(Rejected earlier alternative: triple-tap while Paused. The top-edge swipe is more discoverable and now free, so it wins.)

Flow: top-edge swipe-down → lemmatize current word → binary-search `en.dict` → show a dismissable definition overlay (reuse existing text render) with sense 1 of N and a "1/4" counter. **Swipe left/right pages through senses**; any tap or BOOT press closes the overlay back to Paused reading. If `/dict/en.dict` is absent, the gesture is a no-op (feature auto-disabled) and an About/Settings line notes the dictionary isn't installed.

Requires no new hardware, no network, no new menu, no multi-touch (the CST92xx panel is single-touch).

## Definition of done
- [x] `tools/build_dictionary.py` produces byte-sorted `en.dict` + `en.exc` from WordNet; self-check passes. (Built: 83,458 headwords / 8.6 MB, 5,825 exceptions.)
- [ ] Files copied to `/dict/` on the SD card; device detects them at boot. (Files staged at ~/Downloads/rsvpnano-dict/dict/.)
- [x] Binary-search lookup returns correct gloss for exact words. (Validated against real data; <200 ms expected — measure on device.)
- [x] Morphy-lite resolves regular inflections and irregulars via exceptions (validated: cats→cat, studies→study, mice→mouse, wolves→wolf, children→child).
- [x] Top-edge swipe-down opens the definition overlay for the current word (Main-menu-open removed from that gesture; Main menu still reachable via power button); any tap/BOOT dismisses to reading. (Implemented; verify on device.)
- [x] Overlay shows all senses; swipe left/right pages through them with an "n/N" counter. (Implemented; verify on device.)
- [x] Missing-dict path: gesture is a silent no-op (renderActiveReader), no crash.
- [x] CC-BY-derived WordNet attribution present on card (`/dict/LICENSE.txt`).

Firmware compiles clean (RAM 25.5%, Flash 35.5%). Remaining: flash the build + copy `/dict/` to the card + on-device verification.

## Out of scope (v1)
Phrase/collocation lookup, non-English dictionaries, reverse/semantic lookup, on-screen word selection (RSVP already gives us the one word). POS auto-disambiguation is out — all senses are shown and the reader picks.

## Risk / likelihood
Low risk, high likelihood. It's a well-trodden pattern (sorted-file binary search + suffix stemming) on a device that already reads SD and renders text. The two real gotchas are (1) build-time vs device sort-order agreement and (2) keeping glosses short enough for the screen — both handled above. Rough effort: a weekend.
