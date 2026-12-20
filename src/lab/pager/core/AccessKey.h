#pragma once

#include <cstddef>

#include "lab/pager/core/PagerTuning.h"

// The optional shared key in /config/pager.conf ("key=..."). With a key set,
// every request must carry k=<key>.
namespace lab::pager {

enum class ConfLine : unsigned char {
  Ignored,  // blank, a comment, or another setting
  Key,      // a usable key was copied to `key`
  BadKey,   // a key= line whose value is empty, too long or has other characters
};

// Parses one line of pager.conf. A key may use A-Z a-z 0-9 . _ - only (so it
// can go in a URL and in the HTML form without escaping) and at most
// kMaxKeyChars characters. Surrounding spaces and a line ending are ignored.
ConfLine parseConfLine(const char *line, char *key, size_t cap);

// Compares in time that does not depend on where the strings differ.
bool keyMatches(const char *expected, const char *given);

}  // namespace lab::pager
