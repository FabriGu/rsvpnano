#pragma once

#include <cstddef>

// Every tiny-font string the Pager draws (docs/lab-style.md section 7): caps,
// only glyphs the 5x7 font has (no ' = @ [ ] | $ ^ ~ { }), at most 43
// characters. The host test walks kAllStrings. The canonical Lab strings
// (lab/ui/LabText.h) are used directly where one exists. The options list is
// drawn by the menu in the reader typeface; its rows live in PagerHistory.cpp.
// The serif example under the first-run headline ("curl ... msg=hi") is not
// here: it needs '=', which only the serif face has.
namespace lab::pager::strings {

// Header and link.
constexpr char kTitle[] = "PAGER";
constexpr char kMessage[] = "MESSAGE";
constexpr char kUrgent[] = "URGENT";
constexpr char kMeter[] = "METER";  // the title of a lane's history line
constexpr char kOffline[] = "OFFLINE";
constexpr char kDnd[] = "DND";

// Idle.
constexpr char kHostName[] = "RSVP-BAR.LOCAL";
constexpr char kNoWifiRetrying[] = "NO WI-FI - RETRYING";
constexpr char kSwipeForOptions[] = "SWIPE UP OR DOWN FOR OPTIONS";
constexpr char kNewFormat[] = "%u NEW";
constexpr char kNothingNew[] = "NOTHING NEW";
constexpr char kTapToRead[] = "TAP TO READ";
// Degraded notes, in the order the footer rotates through them.
constexpr char kNoteNoSdCard[] = "NO SD CARD - HISTORY NOT SAVED";         // accent
constexpr char kNoteStorageError[] = "STORAGE ERROR - HISTORY NOT SAVED";  // accent
constexpr char kNoteNoSpeaker[] = "NO SPEAKER - WATCH THE SCREEN";         // accent
constexpr char kNoteNoMotion[] = "NO MOTION SENSOR - TAP TO READ";         // accent
constexpr char kNoteNoNameLookup[] = "NO NAME LOOKUP - USE THE IP";        // accent
constexpr char kNoteKeyRequired[] = "KEY REQUIRED - SEND K WITH EACH CALL";  // dim
constexpr char kNoteLearnFlat[] = "LEAVE ME FLAT TO LEARN FACE-DOWN";        // dim
constexpr char kNoteClockNotSet[] = "CLOCK NOT SET - NO TIMES";              // dim

// Card.
constexpr char kMoreWordsFormat[] = "TAP TO READ - %u MORE WORDS";
constexpr char kTapToClear[] = "TAP TO CLEAR";
constexpr char kTapToClose[] = "TAP TO CLOSE";
constexpr char kWaitingFormat[] = "+%u WAITING";

// Meters.
constexpr char kTapToClearFinished[] = "TAP TO CLEAR FINISHED";

// Ask.
constexpr char kAskHint[] = "TAP A SIDE OR TILT THAT END DOWN";
constexpr char kLevelToTilt[] = "LEVEL ME TO TILT";
constexpr char kAnswerSent[] = "ANSWER SENT";
constexpr char kExpired[] = "EXPIRED - NO ANSWER SENT";

// Notices (headline, detail, action).
constexpr char kConnecting[] = "CONNECTING";
constexpr char kWifiFailed[] = "WI-FI FAILED";
constexpr char kRadioBusy[] = "RADIO BUSY";
constexpr char kUpdateCheckRunning[] = "UPDATE CHECK RUNNING";
constexpr char kBadKey[] = "BAD PAGER KEY";
constexpr char kKeyRule[] = "KEY MUST BE LETTERS AND DIGITS";
constexpr char kFixKey[] = "FIX /CONFIG/PAGER.CONF";
constexpr char kLowBattery[] = "LOW BATTERY";
constexpr char kChargeFirst[] = "CHARGE ME FIRST";

constexpr const char *kAllStrings[] = {
    kTitle, kMessage, kUrgent, kMeter, kOffline, kDnd, kHostName, kNoWifiRetrying,
    kSwipeForOptions, kNewFormat, kNothingNew, kTapToRead, kNoteNoSdCard, kNoteStorageError,
    kNoteNoSpeaker, kNoteNoMotion, kNoteNoNameLookup, kNoteKeyRequired, kNoteLearnFlat,
    kNoteClockNotSet, kMoreWordsFormat, kTapToClear, kTapToClose, kWaitingFormat,
    kTapToClearFinished, kAskHint, kLevelToTilt, kAnswerSent, kExpired, kConnecting,
    kWifiFailed, kRadioBusy, kUpdateCheckRunning, kBadKey, kKeyRule, kFixKey, kLowBattery,
    kChargeFirst,
};
constexpr size_t kStringCount = sizeof(kAllStrings) / sizeof(kAllStrings[0]);

}  // namespace lab::pager::strings
