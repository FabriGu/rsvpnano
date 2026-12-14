# HANDOFF — RSVP Nano

> Snapshot: 2026-09-01 · Status: active

## What this project is
Firmware for a handheld ESP32-S3 e-reader (Waveshare ESP32-S3-Touch-LCD-3.49) that shows books one word at a time (RSVP speed-reading). Books live on a FAT32 microSD card as `.rsvp` files (converted from EPUB/txt/etc.). This session added an offline dictionary and fixed menu navigation.

## Current state
| Artifact | Location | Status |
|---|---|---|
| Dictionary lookup module | `src/text/Dictionary.{h,cpp}` | ✅ built + validated |
| Dictionary UI (overlay, gesture) | `src/app/App.cpp`, `src/display/DisplayManager.cpp` | ✅ compiled, flashed to device |
| Offline dict build tool | `tools/build_dictionary.py` | ✅ self-check passes |
| Dict data on SD | card `/dict/en.dict`+`en.exc` (9 MB) | 🚧 copied but **not cleanly ejected** — re-verify |
| Quick Settings "Resume reading" fix | `src/app/App.cpp` | ✅ flashed, confirmed on device by user |
| "Sync" moved to Main menu | `src/app/App.cpp` | 🚧 compiled, **NOT yet flashed** |
| Feature spec | `specs/sd-dictionary.md` | ✅ |
| Test book (Kwaidan) | card `/books/books/kwaidan.rsvp` | ✅ reads fine |
| All changes | uncommitted (`git status`) | 🚧 not committed |

Build/verify: `pio run -e waveshare_esp32s3_touch_lcd_349_rev1` (compiles clean, RAM 25.5%, Flash 35.6%).

## Locked decisions
1. Dictionary = **binary search over a sorted SD text file**, not embeddings — it's exact word→def lookup, embeddings are the wrong tool and too heavy.
2. Data source = **WordNet 3.1** (`build_dictionary.py --wndb <dict> --out <sd>/dict`) — permissive, short glosses fit the tiny screen.
3. Dictionary trigger = **top-edge swipe-down**, which **replaced** the Main-menu-open on that gesture. The Main menu is now reached via the **power button** (and this session also added a "Sync" row to the Main menu).
4. All senses kept; overlay pages them with left/right swipe + "n/N" counter; tap or BOOT closes.
5. Build-tool sort order MUST equal the device's unsigned-byte `strcmp` — change neither alone or binary search breaks.

## Open items
1. **Re-verify `/dict` on the SD card** — it was copied but the volume vanished before a clean eject, so writes may be unflushed. Re-mount (device → Sync → USB Sync), confirm `en.dict`/`en.exc` present + full size, eject properly.
2. **Flash the "Sync in Main menu" build** — compiled, not on the device yet. Same flash ordeal (see gotchas).
3. **Test the dictionary on-device** — swipe down on a word; verify definition + sense paging + <200 ms feel.
4. **Commit** the dictionary + menu work (currently all uncommitted).
5. Optional permanent fix: add `-DARDUINO_USB_CDC_ON_BOOT=1` to make flashing painless (tradeoff noted in memory).

## Gotchas learned
- **AVOID software-reset flashing** — firmware is `ARDUINO_USB_MODE=0` TinyUSB with no CDC-on-boot, so there is NO software path to the bootloader. Only hardware works: **hold BOOT → tap RESET → keep holding BOOT**, flash with `--before no_reset --after no_reset`, release BOOT after. Full recipe in `~/.claude/.../memory/flashing-rsvpnano.md`.
- **AVOID the wrong board** — a separate **x3-eink-dashboard ESP32-C3** is often on the same USB bus (`usbmodem31101`); confirm chip with esptool `chip_id` (C3 ≠ S3). The C3 is what's plugged in right now, not the RSVP.
- **AVOID a parallel serial grabber** — another Claude session's loop globbed `/dev/cu.usbmodem*` and ate esptool's sync bytes ("No serial data received"). Pause it before flashing.
- **AVOID grepping "Hash of data verified" as flash success** — it matches the bootloader's verify and gives false success on a half-written firmware. Use esptool's exit code.
- Bad/charge-only USB-C cables cause "serial noise/corruption" mid-flash — use a known-good data cable, direct to the Mac.

## Pointers
- Feature spec: `specs/sd-dictionary.md`
- Built-in memory: `~/.claude/projects/-Users-fabrizioguccione-Projects-rsvpnano/memory/` (`flashing-rsvpnano.md`, `rsvpnano-dictionary.md`)
- Board 3D model / mechanical (for the case project): `~/Downloads/rsvpnano-case/` (Waveshare STEP+DWG); board ≈ 99.7 × 35.9 mm. Official Case A=18650, Case B=LiPo (case STLs not published — design around the STEP).
- Dict data staged at `~/Downloads/rsvpnano-dict/dict/`.
