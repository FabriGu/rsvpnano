#include "lab/core/LabFormat.h"

#include <cstdio>

#include "lab/core/ClockMath.h"

namespace lab::core {

namespace {

// snprintf's result -> the length actually in the buffer (it truncates).
size_t written(int result, size_t size) {
  if (size == 0 || result < 0) {
    return 0;
  }
  const size_t length = static_cast<size_t>(result);
  return length < size ? length : size - 1;
}

}  // namespace

size_t formatSeconds(uint32_t ms, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  return written(std::snprintf(out, size, "%lu.%lu", static_cast<unsigned long>(ms / 1000u),
                               static_cast<unsigned long>((ms % 1000u) / 100u)),
                 size);
}

size_t formatDuration(uint32_t seconds, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  unsigned long value = seconds;
  char unit = 'S';
  if (seconds >= 86400u) {
    value = seconds / 86400u;
    unit = 'D';
  } else if (seconds >= 3600u) {
    value = seconds / 3600u;
    unit = 'H';
  } else if (seconds >= 60u) {
    value = seconds / 60u;
    unit = 'M';
  }
  return written(std::snprintf(out, size, "%lu%c", value, unit), size);
}

size_t formatCountdown(uint32_t seconds, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  if (seconds >= 3600u) {
    return formatDuration(seconds, out, size);
  }
  return written(std::snprintf(out, size, "%lu:%02lu", static_cast<unsigned long>(seconds / 60u),
                               static_cast<unsigned long>(seconds % 60u)),
                 size);
}

size_t formatAge(uint32_t seconds, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  if (seconds < 60u) {
    return written(std::snprintf(out, size, "NOW"), size);
  }
  char duration[16];
  formatDuration(seconds, duration, sizeof(duration));
  return written(std::snprintf(out, size, "%s AGO", duration), size);
}

size_t formatDate(int32_t dayNumber, char *out, size_t size) {
  if (out == nullptr || size == 0) {
    return 0;
  }
  int32_t year = 1970;
  uint32_t month = 1;
  uint32_t day = 1;
  civilFromDays(dayNumber, year, month, day);
  return written(std::snprintf(out, size, "%04ld-%02lu-%02lu", static_cast<long>(year),
                               static_cast<unsigned long>(month), static_cast<unsigned long>(day)),
                 size);
}

}  // namespace lab::core
