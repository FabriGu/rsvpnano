#pragma once

#include "lab/core/TinyText.h"

// The canonical Lab strings (docs/lab-style.md section 7). Use these instead of
// retyping a problem headline, so every mode says the same thing the same way.
namespace lab::ui {

constexpr char kNoMotionSensor[] = "NO MOTION SENSOR";
constexpr char kNoSpeaker[] = "NO SPEAKER";
constexpr char kNoSdCard[] = "NO SD CARD";
constexpr char kClockNotSet[] = "CLOCK NOT SET";
constexpr char kFixClock[] = "LAB > SET CLOCK";
constexpr char kOutOfMemory[] = "OUT OF MEMORY";
constexpr char kStorageError[] = "STORAGE ERROR";
constexpr char kNoWifi[] = "WI-FI NOT SET";
constexpr char kFixWifi[] = "SETTINGS > WI-FI";
constexpr char kBackToLab[] = "BOOT FOR LAB LIST";
constexpr char kCancelSuffix[] = " - SWIPE TO CANCEL";
constexpr char kLeaving[] = "LEAVING";

static_assert(core::tinyTextOk(kNoMotionSensor), "tiny font");
static_assert(core::tinyTextOk(kNoSpeaker), "tiny font");
static_assert(core::tinyTextOk(kNoSdCard), "tiny font");
static_assert(core::tinyTextOk(kClockNotSet), "tiny font");
static_assert(core::tinyTextOk(kFixClock), "tiny font");
static_assert(core::tinyTextOk(kOutOfMemory), "tiny font");
static_assert(core::tinyTextOk(kStorageError), "tiny font");
static_assert(core::tinyTextOk(kNoWifi), "tiny font");
static_assert(core::tinyTextOk(kFixWifi), "tiny font");
static_assert(core::tinyTextOk(kBackToLab), "tiny font");
static_assert(core::tinyTextOk(kCancelSuffix), "tiny font");
static_assert(core::tinyTextOk(kLeaving), "tiny font");

}  // namespace lab::ui
