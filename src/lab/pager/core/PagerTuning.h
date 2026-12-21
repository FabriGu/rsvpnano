#pragma once

#include <cstddef>
#include <cstdint>

// Every number the Pager can be tuned with. None of them has run on hardware:
// docs/lab/pager.md says which symptom each one fixes. The tap guard (300 ms)
// is lab::core::TapGuard's, not the Pager's.
namespace lab::pager {

// ===========================================================================
// TUNE ON DEVICE: motion, chime, dim, cadence, card fold, lanes.
// ===========================================================================

// --- Motion ----------------------------------------------------------------
constexpr float kRaiseG = 0.25f;              // high-passed acceleration of a pick-up
// A pick-up keeps moving; a knock on the desk is over in a few tens of ms.
constexpr uint32_t kRaiseHoldMs = 80;
constexpr uint32_t kRaiseRefractoryMs = 1500;
constexpr uint32_t kRaiseGravityTauMs = 400;
constexpr uint32_t kRaiseStaleGapMs = 500;    // sample gap that restarts the filter
constexpr float kFlipThresholdG = 0.75f;      // az * sign below -this = face-down
constexpr float kFlipExitG = 0.50f;           // az * sign above -this = face-up again
constexpr uint32_t kFlipHoldMs = 400;
// Silent Z learning: |az| at least this, high-pass under kRaiseG / 2, held
// for kZLearnMs, means "lying flat, screen up": its sign becomes pg_zsign.
constexpr float kZCalibrateMinG = 0.80f;
constexpr uint32_t kZLearnMs = 5000;
constexpr float kTiltAnswerG = 0.35f;         // long-axis gravity that counts as a tilt
constexpr float kTiltLevelG = 0.15f;          // below this the bar is "level"
constexpr uint32_t kTiltAnswerHoldMs = 500;

// --- Chime -----------------------------------------------------------------
constexpr uint32_t kChimeMinGapMs = 10000;
// Urgent messages always alert, but a looping script must not be able to
// machine-gun the speaker.
constexpr uint32_t kUrgentChimeMinGapMs = 3000;
constexpr size_t kBurstCount = 4;           // this many non-urgent messages...
constexpr uint32_t kBurstWindowMs = 10000;  // ...inside this window fold into "N NEW"
constexpr uint32_t kUrgentRebeepMs = 60000;
constexpr uint32_t kUrgentMaxMs = 300000;   // no re-beeps and no pulse after this
constexpr uint32_t kUrgentPulseMs = 500;    // inverted / normal half period

// --- Dim -------------------------------------------------------------------
constexpr uint8_t kIdleDimPercent = 8;
constexpr uint32_t kIdleDimAfterMs = 20000;  // any view but Ask, Replay, a pulsing card

// --- Cadence ---------------------------------------------------------------
constexpr uint16_t kReplayMinWpm = 60;
constexpr uint16_t kReplayMaxWpm = 1000;
constexpr uint32_t kReplayTailMs = 500;     // the last word stays this much longer
constexpr uint32_t kAskFlashMs = 900;       // the chosen half blinks this long
constexpr uint32_t kAskBlinkMs = 150;       // ...with this half period
constexpr uint32_t kAskExpiredMs = 1500;    // "EXPIRED - NO ANSWER SENT" stays this long
constexpr uint32_t kAskTiltRedrawMs = 33;   // the tilt fill, only while tilting
constexpr uint32_t kMinRenderGapMs = 100;   // a full flush takes about 35 ms
constexpr uint32_t kSlowRedrawMs = 1000;    // heartbeat dot, ages, countdowns
constexpr uint32_t kFooterRotateMs = 4000;  // idle footer: address and degraded notes
constexpr uint32_t kMeterRedrawMs = 250;    // the indeterminate sweep moves once per redraw
constexpr uint32_t kMeterPulseMs = 500;     // WAITING pulse half period...
constexpr uint32_t kMeterPulseForMs = 60000;  // ...for this long, then steady
constexpr uint32_t kReconnectAfterMs = 10000;  // Wi-Fi down this long: join again
constexpr uint32_t kHistoryIdleCloseMs = 30000;  // an untouched history list closes itself

// --- Card fold -------------------------------------------------------------
// A normal card nobody touched or picked up for this long folds into the idle
// screen's "N NEW" (still unread). Urgent cards never fold.
constexpr uint32_t kCardFoldMs = 45000;

// --- Lanes -----------------------------------------------------------------
constexpr size_t kMaxMeters = 5;
constexpr size_t kEtaSamples = 8;              // update history used for the ETA
constexpr uint32_t kMeterStaleMs = 600000;     // Running, no update: lane goes grey
constexpr uint32_t kStallAlertMs = 900000;     // Running, no update: one quiet "STALLED"
constexpr uint32_t kMeterAbandonMs = 3600000;  // Running, no update: lane is removed
constexpr uint32_t kWaitingAbandonMs = 14400000;  // Waiting, no update: removed after 4 h
constexpr uint32_t kMeterFinishedLingerMs = 600000;  // DONE lanes stay this long
// A lane entering Waiting chimes only after this much Running: an agent that
// answers within a minute is being watched anyway.
constexpr uint32_t kWaitChimeMinRunMs = 60000;

// ===========================================================================
// LIMITS AND FONT FACTS: sizes the API, the log and the fonts depend on.
// ===========================================================================

// --- Network ---------------------------------------------------------------
constexpr size_t kMaxBodyBytes = 2048;    // larger request bodies get 413
constexpr size_t kMaxMessageChars = 500;  // message text is clamped to this
constexpr size_t kMaxTitleChars = 32;
constexpr size_t kMaxIdChars = 15;        // meter id
constexpr size_t kMaxLabelChars = 15;     // meter label
constexpr size_t kMaxNoteChars = 40;      // meter note
constexpr size_t kMaxQuestionChars = 60;
constexpr size_t kMaxOptionChars = 12;
constexpr size_t kMaxKeyChars = 64;       // key=... in /config/pager.conf

// --- Power -----------------------------------------------------------------
constexpr uint8_t kLowBatteryExitPercent = 10;
constexpr uint32_t kExitNoticeMs = 2000;  // a "why I am leaving" screen stays this long

// --- Messages --------------------------------------------------------------
constexpr size_t kHistorySize = 20;      // messages kept in memory and listed
constexpr size_t kMaxTokenChars = 24;    // longer words are ellipsized

// --- Ask -------------------------------------------------------------------
constexpr uint32_t kAskDefaultTimeoutS = 120;
constexpr uint32_t kAskMinTimeoutS = 5;
constexpr uint32_t kAskMaxTimeoutS = 3600;
constexpr int kAskSplitX = 320;               // taps left of this pick option A

// --- Motion sensor ---------------------------------------------------------
// No motion sample for this long: the sensor is treated as gone (face-down is
// cancelled, the idle screen says so) until samples come back. Above the
// sensor's own 2 s back-off after failed reads.
constexpr uint32_t kImuLostMs = 3000;

// --- Large text (the tiny 5x7 font) ------------------------------------------
constexpr int kTinyGlyphAdvance = 6;  // 5 px glyph + 1 px gap, per scale step
constexpr int kTinyGlyphHeight = 7;
constexpr int kTinyScaleMax = 17;     // 7 x 17 = 119: the largest that fits the 120 px body
constexpr int kTinyScaleMin = 4;
constexpr int kLargeTextMaxWidthPx = 616;  // the body between the 12 px margins
constexpr int kBodyHeightPx = 120;         // lab::ui body: y 26..146
// Card layout: one line from scale 17 down to 6, else two lines at 8, 7, 6.
constexpr int kCardOneLineMinScale = 6;
constexpr int kCardTwoLineMaxScale = 8;
constexpr int kCardTwoLineMinScale = 6;
// Replay: one scale per message, 10 down to 4, so every word's ORP letter sits
// at the same x (its left edge at kReplayAnchorX) and the word stays inside
// the margins (12..628).
constexpr int kReplayAnchorX = 256;
constexpr int kReplayScaleMax = 10;
constexpr int kReplayScaleMin = 4;
constexpr int kReplayLeftPx = 12;
constexpr int kReplayRightPx = 628;

// --- Log -------------------------------------------------------------------
constexpr size_t kLogRotateBytes = 262144;
constexpr size_t kLogTailBytes = 8192;
constexpr size_t kLogLineMax = 600;  // epoch, priority, title and 500 characters of text

}  // namespace lab::pager
