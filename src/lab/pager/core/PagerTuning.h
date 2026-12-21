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
constexpr float kZCalibrateMinG = 0.80f;      // |az| needed to learn the Z sign
constexpr float kTiltAnswerG = 0.35f;         // long-axis gravity that counts as a tilt
constexpr float kTiltLevelG = 0.15f;          // below this the bar is "level"
constexpr uint32_t kTiltAnswerHoldMs = 500;

// --- Chime -----------------------------------------------------------------
constexpr uint32_t kChimeMinGapMs = 10000;
// Urgent messages always alert, but a looping script must not be able to
// machine-gun the speaker.
constexpr uint32_t kUrgentChimeMinGapMs = 3000;
constexpr size_t kBurstCount = 4;           // this many non-urgent messages...
constexpr uint32_t kBurstWindowMs = 10000;  // ...inside this window collapse to "N NEW"
constexpr uint32_t kUrgentRebeepMs = 60000;
constexpr uint32_t kUrgentMaxMs = 300000;   // no re-beeps and no pulse after this
constexpr uint32_t kUrgentPulseMs = 500;    // inverted / normal half period
constexpr uint32_t kDndSummaryMs = 2500;    // "3 NEW" after do-not-disturb ends

// --- Dim -------------------------------------------------------------------
constexpr uint8_t kIdleDimPercent = 8;
constexpr uint32_t kIdleDimAfterMs = 20000;

// --- Cadence ---------------------------------------------------------------
constexpr uint16_t kReplayMinWpm = 60;
constexpr uint16_t kReplayMaxWpm = 1000;
constexpr uint32_t kReplayTailMs = 500;     // the last word stays this much longer
constexpr uint32_t kAskFlashMs = 900;       // the chosen half flashes this long
constexpr uint32_t kMinRenderGapMs = 100;   // a full flush takes about 35 ms
constexpr uint32_t kSlowRedrawMs = 1000;    // heartbeat dot, ages, countdowns
constexpr uint32_t kMeterRedrawMs = 250;
constexpr uint32_t kMeterPulseMs = 500;     // WAITING pulse half period
constexpr uint32_t kReconnectAfterMs = 10000;  // Wi-Fi down this long: join again
constexpr uint32_t kHistoryIdleCloseMs = 30000;  // an untouched history list closes itself

// --- Lanes -----------------------------------------------------------------
constexpr size_t kMaxMeters = 3;
constexpr size_t kEtaSamples = 8;              // update history used for the ETA
constexpr uint32_t kMeterStaleMs = 600000;     // no update: lane goes grey
constexpr uint32_t kStallAlertMs = 900000;     // no update: one "STALLED" message
constexpr uint32_t kMeterAbandonMs = 3600000;  // no update: lane is removed
constexpr uint32_t kMeterFinishedLingerMs = 600000;  // DONE / FAILED lanes stay this long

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
constexpr size_t kStaticWords = 3;       // this many words or fewer: no replay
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
constexpr uint32_t kCalibratePromptMs = 30000;   // "LAY ME FLAT..." gives up after this

// --- Large text (the tiny 5x7 font) ------------------------------------------
constexpr int kLargeTextMaxWidthPx = 620;
constexpr int kTinyScaleMax = 18;
constexpr int kTinyScaleMin = 4;
constexpr int kTinyGlyphAdvance = 6;  // 5 px glyph + 1 px gap, per scale step
constexpr int kTinyGlyphHeight = 7;

// --- Log -------------------------------------------------------------------
constexpr size_t kLogRotateBytes = 262144;
constexpr size_t kLogTailBytes = 8192;
constexpr size_t kLogLineMax = 600;  // epoch, priority, title and 500 characters of text

}  // namespace lab::pager
