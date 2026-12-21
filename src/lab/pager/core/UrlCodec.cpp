#include "lab/pager/core/UrlCodec.h"

#include <algorithm>
#include <cstring>

namespace lab::pager {

namespace {

int hexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

}  // namespace

bool urlDecode(const char *in, size_t inLen, char *out, size_t cap, size_t maxChars) {
  if (out == nullptr || cap == 0) {
    return false;
  }
  out[0] = '\0';
  if (in == nullptr) {
    return inLen == 0;
  }
  const size_t limit = std::min(maxChars, cap - 1);
  size_t length = 0;
  for (size_t i = 0; i < inLen; ++i) {
    char decoded = in[i];
    if (decoded == '\0') {
      break;  // the caller's length was longer than the string
    }
    if (decoded == '+') {
      decoded = ' ';
    } else if (decoded == '%') {
      // Both digits must lie inside the input: "%4" at the very end is
      // malformed, not a reason to look at in[inLen].
      if (i + 2 >= inLen) {
        out[0] = '\0';
        return false;
      }
      const int high = hexValue(in[i + 1]);
      const int low = high < 0 ? -1 : hexValue(in[i + 2]);
      if (high < 0 || low < 0 || (high == 0 && low == 0)) {
        out[0] = '\0';
        return false;
      }
      decoded = static_cast<char>((high << 4) | low);
      i += 2;
    }
    if (length < limit) {
      out[length++] = decoded;
    }
    // Past the clamp the rest is still validated, so a malformed tail is
    // reported rather than silently accepted.
  }
  out[length] = '\0';
  return true;
}

bool startsWithField(const char *body, const char *key) {
  if (body == nullptr || key == nullptr) {
    return false;
  }
  const size_t keyLength = std::strlen(key);
  return keyLength > 0 && std::strncmp(body, key, keyLength) == 0 && body[keyLength] == '=';
}

bool formField(const char *body, const char *key, char *out, size_t cap, size_t maxChars) {
  if (out != nullptr && cap > 0) {
    out[0] = '\0';
  }
  if (body == nullptr || key == nullptr || key[0] == '\0') {
    return false;
  }
  const size_t keyLength = std::strlen(key);
  const char *cursor = body;
  while (*cursor != '\0') {
    const char *end = std::strchr(cursor, '&');
    const size_t pairLength = end != nullptr ? static_cast<size_t>(end - cursor) : std::strlen(cursor);
    if (pairLength > keyLength && std::strncmp(cursor, key, keyLength) == 0 &&
        cursor[keyLength] == '=') {
      return urlDecode(cursor + keyLength + 1, pairLength - keyLength - 1, out, cap, maxChars);
    }
    if (end == nullptr) {
      break;
    }
    cursor = end + 1;
  }
  return false;
}

}  // namespace lab::pager
