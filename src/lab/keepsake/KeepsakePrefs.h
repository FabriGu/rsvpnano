#pragma once

// Preference keys owned by Keepsakes (NVS namespace "rsvp", prefix ks_, at
// most 15 characters).
namespace lab::keepsake {

constexpr const char *kPrefCapture = "ks_on";   // bool, default true: capture while reading
constexpr const char *kPrefKnock = "ks_knock";  // bool, default true: double knock on a stand
constexpr const char *kPrefSound = "ks_snd";    // bool, default true: one cue per keep
constexpr const char *kPrefReturn = "ks_ret";   // blob: ReturnPoint (core/ReturnPoint.h)
constexpr const char *kPrefTip = "ks_tip";      // bool: the screensaver tip was shown

}  // namespace lab::keepsake
