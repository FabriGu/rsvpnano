#pragma once

// Preference keys owned by Keepsakes (NVS namespace "rsvp", prefix ks_, at
// most 15 characters).
namespace lab::keepsake {

constexpr const char *kPrefCapture = "ks_on";        // bool, default true: capture while reading
constexpr const char *kPrefKnock = "ks_knock";       // bool, default true: double knock on a stand
constexpr const char *kPrefSound = "ks_snd";         // bool, default true: one beep per keep
constexpr const char *kPrefOrigPath = "ks_o_path";   // string: return point, book the reader was in
constexpr const char *kPrefOrigIndex = "ks_o_idx";   // uint: and the word
constexpr const char *kPrefDestPath = "ks_d_path";   // string: book the jump opened
constexpr const char *kPrefDestIndex = "ks_d_idx";   // uint: its saved place before the jump
constexpr const char *kPrefJumpIndex = "ks_j_idx";   // uint: the word the jump opened it at

}  // namespace lab::keepsake
