#pragma once

#include <cstddef>
#include <cstdint>

// The Lab's number and time formats (docs/lab-style.md section 7). Arduino-free.
// Each writes into out (always NUL-terminated when size > 0) and returns the
// length written (0 when size is 0).
namespace lab::core {

// Tenths, truncated: 41234 ms -> "41.2". Callers add " S".
size_t formatSeconds(uint32_t ms, char *out, size_t size);
// The largest whole unit: "45S", "2M", "3H", "2D".
size_t formatDuration(uint32_t seconds, char *out, size_t size);
// "M:SS" under an hour ("0:05", "59:59"), otherwise formatDuration ("1H").
size_t formatCountdown(uint32_t seconds, char *out, size_t size);
// "NOW" under a minute, otherwise "2M AGO", "3H AGO".
size_t formatAge(uint32_t seconds, char *out, size_t size);
// ISO date of a day number (days since 1970-01-01): "2026-12-20".
size_t formatDate(int32_t dayNumber, char *out, size_t size);

}  // namespace lab::core
