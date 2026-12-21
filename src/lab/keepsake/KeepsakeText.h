#pragma once

#include "lab/core/TinyText.h"

// The deck's own strings (the canonical problems are lab/ui/LabText.h).
namespace lab::keepsake::text {

constexpr char kNoSensor[] = "NO MOTION SENSOR - CAPTURE OFF";
constexpr char kNoSpeaker[] = "NO SPEAKER - WATCH THE NOTE";
constexpr char kCaptureOff[] = "CAPTURE OFF";
constexpr char kNoBook[] = "NO BOOK STORED WITH THIS KEEP";
constexpr char kImportedTap[] = "IMPORTED QUOTE - NO BOOK TO OPEN";
constexpr char kImportedHold[] = "IMPORTED QUOTE - EDIT QUOTES.TXT";
constexpr char kPointNotSaved[] = "RETURN POINT NOT SAVED - NOT OPENED";
constexpr char kJumpGone[] = "BOOK NOT FOUND - NOTHING MOVED";
constexpr char kJumpChanged[] = "BOOK CHANGED - NOTHING MOVED";
constexpr char kReturnGone[] = "BOOK NOT FOUND - HOLD TO FORGET";
constexpr char kReturnChanged[] = "BOOK CHANGED - HOLD TO FORGET";
constexpr char kDeleted[] = "DELETED";
constexpr char kForgotten[] = "FORGOTTEN";
constexpr char kDeleteFailed[] = "DELETE FAILED - SD CARD ERROR";
constexpr char kExportStale[] = "DELETED - MARKDOWN FILE NOT UPDATED";
constexpr char kTip[] = "SCREENSAVER > QUOTES SHOWS YOUR KEEPS";
constexpr char kPromptDelete[] = "TAP TO DELETE - SWIPE TO CANCEL";
constexpr char kPromptForget[] = "TAP TO FORGET - SWIPE TO CANCEL";

static_assert(core::tinyTextOk(kNoSensor) && core::tinyTextOk(kNoSpeaker), "tiny font");
static_assert(core::tinyTextOk(kNoBook) && core::tinyTextOk(kImportedTap), "tiny font");
static_assert(core::tinyTextOk(kImportedHold) && core::tinyTextOk(kPointNotSaved), "tiny font");
static_assert(core::tinyTextOk(kReturnGone) && core::tinyTextOk(kDeleteFailed), "tiny font");
static_assert(core::tinyTextOk(kExportStale) && core::tinyTextOk(kTip), "tiny font");
static_assert(core::tinyTextOk(kPromptDelete) && core::tinyTextOk(kPromptForget), "tiny font");

}  // namespace lab::keepsake::text
