#pragma once

#include <Arduino.h>
#include <Preferences.h>

#include "board/BoardTypes.h"
#include "input/Input.h"
#include "lab/core/Cues.h"

class DisplayManager;

// The Lab framework contract. A pick implements lab::Mode in its own folder and
// talks to the firmware only through lab::Host (see src/lab/README.md and
// docs/lab-modes.md). Bar board only (RSVP_LAB_ENABLED).
namespace lab {

// Preference keys owned by the foundation (NVS namespace "rsvp", max 15 chars).
// Per-pick keys use the prefixes rs_, bc_, lb_, pg_, ks_.
constexpr const char *kPrefAxisFlip = "lab_xflip";   // bool: Motion check flipped the long axis
constexpr const char *kPrefVolume = "lab_vol";       // uchar 0..3: index into audio::kDacLevels
constexpr const char *kPrefTzMinutes = "lab_tz_min"; // short: minutes east of UTC
constexpr const char *kPrefBootMode = "lab_boot";    // string: mode id reopened once after boot

constexpr uint32_t kNoSavedPosition = 0xFFFFFFFFu;
constexpr size_t kReaderSentenceMaxWords = 40;

// What the reader is on right now. Strings are copies; refreshed lazily.
struct ReaderSnapshot {
  String bookTitle;
  String bookPath;      // empty when the built-in demo text is loaded
  String chapterLabel;
  String sentence;      // the sentence around the current word, at most 40 words
  size_t wordIndex = 0;
  size_t wordCount = 0;
  uint8_t progressPercent = 0;
  bool storageBook = false;
};

enum class OpenResult : uint8_t {
  Ok,
  BookNotFound,  // no SD, file missing or unreadable; the previous book is still loaded
  BookChanged,   // loaded, but the word at wordIndex is not expectFirstWord; previous book restored
};

// Services the App lends to a mode. Implemented by an adapter in
// src/app/AppLab.cpp; a mode never includes App.h.
class Host {
 public:
  virtual ~Host() = default;

  virtual DisplayManager &display() = 0;
  virtual Preferences &prefs() = 0;
  virtual bool storageReady() = 0;  // SD card mounted
  virtual const ReaderSnapshot &reader() = 0;
  virtual Board::UiOrientation orientation() = 0;
  virtual uint16_t readerWpm() = 0;

  // False when no Wi-Fi network is configured. The mode connects itself with
  // net::connectStation and must net::disconnect() in exit().
  virtual bool wifiCredentials(String &ssid, String &pass) = 0;
  // True while the boot-time update check owns the radio: do not start Wi-Fi.
  virtual bool otaCheckBusy() = 0;

  virtual uint8_t userBrightnessPercent() = 0;
  virtual uint8_t batteryPercent() = 0;
  virtual bool batteryPresent() = 0;

  // Leave the mode and return to the Lab list. Deferred to the next loop, so it
  // is safe to call from any handler; exit() runs then.
  virtual void requestExit() = 0;

  // Opens the on-screen keyboard. The mode gets onTextEntry() when it closes;
  // update() is not called while it is open. Returns false if it cannot open.
  virtual bool requestTextEntry(const String &title, const String &prompt, const String &initial,
                                size_t maxLen) = 0;

  // Reopen this mode once after the next boot (nullptr clears it).
  virtual void setAutoOpenOnBoot(const char *modeIdOrNull) = 0;

  // Current book path and word index. False when no SD book is loaded.
  virtual bool currentPosition(String &path, uint32_t &wordIndex) = 0;
  // Saved word index for a book, or kNoSavedPosition.
  virtual uint32_t savedPositionFor(const String &path) = 0;
  // Loads a book at a word. expectFirstWord, when not empty, must equal the
  // word found there (guards against an edited file). stayInLab false leaves
  // the Lab for the paused reader on the next loop; true keeps the mode open
  // with the book loaded behind it.
  virtual OpenResult openBookAt(const String &path, uint32_t wordIndex,
                                const String &expectFirstWord, bool stayInLab) = 0;
};

// One Lab screen. All calls are on the main loop.
//
// Drawing: the framework calls render(host, true) after enter() and whenever
// the screen was painted by something else (keyboard closed, battery label
// refresh). A mode draws its own animation frames from update(); it may call
// its render(host, false) from there. Nothing else paints while a mode is open.
class Mode {
 public:
  virtual ~Mode() = default;

  virtual const char *id() const = 0;     // stable, lower case, used for lab_boot
  virtual const char *label() const = 0;  // the row in the Lab list

  virtual void enter(Host &host, uint32_t nowMs) = 0;
  // The single cleanup for everything the mode started (audio, Wi-Fi, gyro,
  // brightness, files). Must be idempotent. Called on every way out, including
  // standby, power off and low battery.
  virtual void exit(Host &host) = 0;
  virtual void update(Host &host, uint32_t nowMs) = 0;  // every loop
  virtual void render(Host &host, bool full) = 0;       // full: repaint everything

  virtual void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) {
    (void)host;
    (void)event;
    (void)nowMs;
  }
  // Return true to consume a button; false gives it the Lab's standard meaning
  // (BOOT tap: Lab list, PWR tap: main menu, BOOT hold: standby). Consume only
  // while a live run would otherwise be lost.
  virtual bool onButton(Host &host, const Input::Event &event, uint32_t nowMs) {
    (void)host;
    (void)event;
    (void)nowMs;
    return false;
  }
  virtual void onTextEntry(Host &host, const String &value, bool committed) {
    (void)host;
    (void)value;
    (void)committed;
  }
  // True keeps the device from idling into standby while the mode is open.
  virtual bool keepAwake() const { return false; }
};

// What a reader hook may do. Implemented in src/app/AppLab.cpp.
class ReaderHookHost {
 public:
  virtual ~ReaderHookHost() = default;

  virtual bool isPlaying() = 0;
  virtual bool isPaused() = 0;
  virtual uint32_t msSinceLastInput() = 0;  // any button or touch event
  virtual size_t currentIndex() = 0;
  virtual size_t wordCount() = 0;
  virtual String wordAt(size_t index) = 0;
  virtual bool wordEndsSentence(size_t index) = 0;
  virtual uint32_t wordIntervalMs() = 0;
  virtual String bookPath() = 0;  // empty for the demo text
  virtual String bookTitle() = 0;
  virtual String chapterLabel() = 0;
  virtual bool usingStorageBook() = 0;
  virtual bool storageReady() = 0;
  virtual Preferences &prefs() = 0;

  // Jumps to a word and restarts word timing there, then repaints.
  virtual void seekAndReplay(size_t index) = 0;
  // Replaces the reader footer status for durationMs (shown even while playing),
  // in ink; urgent (a problem) in accent.
  virtual void showFooterNote(const String &text, uint32_t durationMs, bool urgent = false) = 0;
  // Drops the touch in progress so a finger on the glass cannot scrub or change
  // WPM. Hold-to-play keeps playing.
  virtual void cancelTouch() = 0;
  // Plays a palette cue at Lab Volume, blocking for its length (Confirm: 90 ms).
  // False (and logged) when the speaker is unavailable.
  virtual bool cue(core::Cue c) = 0;
};

// Runs alongside the reader (Keepsake capture). update() is called every loop
// while the reader is paused or playing.
class ReaderHook {
 public:
  virtual ~ReaderHook() = default;
  virtual void update(ReaderHookHost &host, uint32_t nowMs) = 0;
  virtual void onReaderLeave(ReaderHookHost &host) = 0;  // reader closed: flush, forget
};

// The "Quotes" standby screensaver. begin() false means "nothing to show": the
// firmware falls back to the Life screensaver.
class StandbyFace {
 public:
  virtual ~StandbyFace() = default;
  virtual bool begin(Host &host) = 0;
  virtual void update(Host &host, uint32_t nowMs) = 0;
  virtual void end() = 0;
};

}  // namespace lab
