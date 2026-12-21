#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/core/ShakeDetector.h"

// Every number Keepsakes can be tuned with, in one place. None of it has run on
// hardware yet: docs/lab/keepsake.md lists the tuning pass and which constant
// each step changes.
namespace lab::keepsake {

// --- Arming -----------------------------------------------------------------
// Paused capture stays armed this long after the last button or touch. A keep
// is not an input, so a device paused in a bag goes deaf after 10 s.
constexpr uint32_t kPausedArmMs = 10000;

// --- Shake ------------------------------------------------------------------
// A deliberate 4-6 Hz shake: four alternating swings above 1.2 g with 50-140 ms
// between them. Brisk walking (2.5 Hz) and jogging (3 Hz) swing too slowly and
// fail the gap test however hard the steps land.
constexpr core::ShakeConfig kShake = {
    1.2f,  // peakG
    4,     // crossings
    50,    // minGapMs
    140,   // maxGapMs
    600,   // windowMs
    0,     // refractoryMs: none; RestGate (KeepGestures) is the one dead time
    500,   // gravityTauMs
};

// --- Double knock (bar on a stand or desk) ----------------------------------
constexpr uint32_t kStandStillMs = 2000;        // gravity must have been steady this long
constexpr float kStandStillToleranceG = 0.05f;  // about 3 degrees of drift
constexpr float kKnockPeakG = 0.5f;             // high-passed level a knock must reach
constexpr uint32_t kKnockMaxWidthMs = 60;       // first to last sample above the quiet level
// The ring-down of a knock swings through zero. The knock is over only when
// the level has stayed quiet this long, so a zero crossing does not end it.
constexpr uint32_t kKnockSettleMs = 40;
constexpr uint32_t kKnockGapMinMs = 150;        // first knock to second knock
constexpr uint32_t kKnockGapMaxMs = 400;
constexpr float kKnockQuietG = 0.12f;           // "nothing is happening" level
constexpr uint32_t kKnockQuietMs = 200;         // quiet needed before and after the pair
constexpr uint32_t kKnockGravityTauMs = 500;
constexpr float kKnockGravityClampG = 0.2f;     // a knock may not drag "down" with it
constexpr uint32_t kKnockStaleGapMs = 500;      // sample hole that voids the filter state
// A tap on the glass (double tap locks play) is also two knocks. A knock pair
// only counts when no button or touch arrived from this long before its first
// knock until it was recognised.
constexpr uint32_t kKnockInputGuardMs = 300;

// --- Burst and duplicate rules ----------------------------------------------
constexpr size_t kBurstMaxKeeps = 3;           // keeps allowed inside the window
constexpr uint32_t kBurstWindowMs = 60000;
constexpr uint32_t kBurstLockoutMs = 60000;    // further keeps are dropped this long
constexpr size_t kDuplicateMemory = 4;         // recent keeps checked for "ALREADY KEPT"
// After every recognised gesture (keep, swap, undo or refusal) the bar must come
// to rest before another one counts, so one long shake is one keep and not a
// keep plus a swap. This is the only dead time: the detectors have none.
constexpr float kRestLevelG = 0.6f;            // high-passed level that still counts as shaking
constexpr uint32_t kRestMs = 300;              // this long under it is "at rest"

// --- Sentence choice ---------------------------------------------------------
constexpr size_t kWordHistorySize = 32;        // (time, word) pairs remembered
constexpr uint32_t kKeepReactionMs = 350;      // hand lags the eye by about this
constexpr size_t kNewSentenceGraceWords = 3;   // this early in a sentence means the last one
constexpr uint32_t kNewSentenceGraceMs = 600;
constexpr size_t kMaxSentenceScanWords = 80;   // words examined each way, never more
constexpr size_t kTrimWordsEachSide = 40;      // kept around the anchor of an overlong sentence

// --- Capture feedback --------------------------------------------------------
// Note lengths are lab::ui's (kNoteMs, kProblemNoteMs). The KEPT note stays up
// for the whole window: when it goes, the keep has been written.
constexpr uint32_t kSwapWindowMs = 3000;       // second gesture swaps, a third undoes
// The pending keep is not written while a shake or knock is still forming at
// the end of the window; this is the longest that can hold the write back.
constexpr uint32_t kSwapGraceMs = 800;
// A gesture made this soon after the reader stopped (thumb lifted, then the
// shake) still answers what was playing, not the word it stopped on.
constexpr uint32_t kPauseToGestureMs = 1000;
constexpr size_t kKeptNoteMaxChars = 40;       // "KEPT: FIRST WORDS ..." in the reader footer
constexpr uint32_t kSensorSilentMs = 3000;     // no samples this long: say so once

// --- Storage -----------------------------------------------------------------
constexpr size_t kMaxKeepsakes = 500;          // line offsets held in RAM (newest win)
constexpr size_t kMaxImportedQuotes = 200;     // lines taken from quotes.txt
constexpr size_t kMaxPathBytes = 256;
constexpr size_t kMaxTitleBytes = 128;
constexpr size_t kMaxChapterBytes = 96;
constexpr size_t kMaxTextBytes = 1024;
// epoch + path + title + chapter + index + percent + text + tabs + newline
constexpr size_t kMaxLineBytes = 1600;
// One Markdown block in UTF-8: every stored character can take two bytes.
constexpr size_t kMaxMarkdownBytes = 2 * (kMaxTextBytes + kMaxTitleBytes + kMaxChapterBytes) + 64;
constexpr size_t kMaxFileTitleChars = 48;      // "<this>.md"

// --- Deck --------------------------------------------------------------------
constexpr uint8_t kCardScalePercents[] = {60, 48, 38, 30};  // largest that fits wins
constexpr size_t kCardScaleCount = sizeof(kCardScalePercents) / sizeof(kCardScalePercents[0]);
// The quote fills the body band (y 26..146, docs/lab-style.md): at each scale
// as many lines as fit in this height, at most kCardLinesCap.
constexpr int kCardAreaHeight = 120;
constexpr int kCardLineGapPx = 4;
constexpr size_t kCardLinesCap = 8;            // the layout's line buffer
constexpr int kCardTextWidthPx = 616;          // 640 less the 12 px margins
constexpr size_t kCardMaxWords = 60;           // bounds the work; cut with "..." only if 30% overflows
// "BACK TO MY PLACE" puts a book's old place back only while that book is
// still within this many words of where the jump opened it. Further than that
// the reader has read on, and the newer place is the one to keep. About five
// minutes of reading: enough to re-read the passage around a keep.
constexpr uint32_t kReturnNearWords = 2000;
// The two header warnings (no motion sensor, no speaker) take turns this often.
constexpr uint32_t kHeaderRotateMs = 4000;
constexpr uint32_t kHoldRepaintMs = 33;        // hold meter: 30 fps at most

// --- Quotes standby face ------------------------------------------------------
constexpr size_t kFaceMaxQuotes = 64;
constexpr size_t kFaceMaxWords = 25;
constexpr size_t kFaceMaxLines = 3;            // a glance, not a page
constexpr uint32_t kQuoteDwellMs = 300000;     // five minutes per quote
constexpr uint8_t kFaceTextAlpha = 120;        // of 255, blended toward the background
constexpr uint8_t kFaceSourceAlpha = 72;
constexpr int kFaceShiftXPx = 12;              // random offset per quote, each way
constexpr int kFaceShiftYPx = 6;

}  // namespace lab::keepsake
