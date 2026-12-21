#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"
#include "lab/keepsake/core/KeepsakeFormat.h"

// Drawing for Lab > Keepsakes (docs/lab-style.md: a canvas screen). The deck
// fills a DeckFrame with what to show; these functions draw it and never
// flush, so the caller flushes the band it changed.
namespace lab::keepsake {

enum class DeckScreen : uint8_t {
  Card,          // a quote, header and footer
  Unreadable,    // a card whose line could not be parsed
  Return,        // "BACK TO MY PLACE"
  Empty,         // nothing kept yet
  NoCard,        // fatal: no SD card
  StorageError,  // fatal: index.tsv unreadable
  NoMemory,      // fatal: no buffers
  Opening,       // a book is loading
};

// Informational notes are dim, confirmations ink, problems accent.
enum class NoteTone : uint8_t { Dim, Ink, Accent };

// A footer note with its own clock (millis(), checked with elapsed()).
struct FooterNote {
  String text;
  NoteTone tone = NoteTone::Dim;
  uint32_t sinceMs = 0;
  uint32_t durationMs = 0;

  void show(const char *note, NoteTone noteTone, uint32_t ms);  // also logged on Serial
  bool expired(uint32_t nowMs);  // true once, when it runs out; it is then empty
  void clear() { text = ""; }
  bool active() const { return !text.isEmpty(); }
};

struct DeckFrame {
  DeckScreen screen = DeckScreen::Empty;
  // Header right: empty means the battery label.
  String status;
  bool statusUrgent = false;
  // Card and Unreadable.
  const KeepRecord *record = nullptr;  // footer metadata
  const char *quote = "";              // storage encoding, cut to kCardMaxWords
  bool imported = false;
  bool doomed = false;                 // the delete hold completed: drawn dim
  // Return.
  const char *returnPath = "";         // the book to go back to
  uint8_t returnPercent = 0;
  // Empty.
  bool knockHint = false;
  // Footer.
  size_t card = 0;
  size_t count = 0;
  String note;                         // replaces the footer row when not empty
  NoteTone noteTone = NoteTone::Dim;
  float hold = -1.0f;                  // hold meter fraction; below 0: none
};

// The whole canvas.
void drawDeck(DisplayManager &d, const DeckFrame &frame);
// One band of a canvas screen (not the fatal or opening notices).
void drawDeckHeader(DisplayManager &d, const DeckFrame &frame);
void drawDeckFooter(DisplayManager &d, const DeckFrame &frame);
// A footer note on its own (over the options list).
void drawFooterNote(DisplayManager &d, const String &note, NoteTone tone);

// "TITLE - CHAPTER - 43% - 2026-12-20" within maxWidthPx: the title is
// shortened first, then the date dropped.
String keepFooter(DisplayManager &d, const KeepRecord &record, int maxWidthPx);

}  // namespace lab::keepsake
