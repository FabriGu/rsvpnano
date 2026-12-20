#include "lab/pager/core/AccessKey.h"

#include <cstring>

namespace lab::pager {

namespace {

bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool isKeyChar(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
         c == '_' || c == '-';
}

}  // namespace

ConfLine parseConfLine(const char *line, char *key, size_t cap) {
  if (key != nullptr && cap > 0) {
    key[0] = '\0';
  }
  if (line == nullptr || key == nullptr || cap == 0) {
    return ConfLine::Ignored;
  }
  while (isBlank(*line)) {
    ++line;
  }
  if (std::strncmp(line, "key", 3) != 0) {
    return ConfLine::Ignored;  // blank, '#' comment, or a setting this build does not know
  }
  line += 3;
  while (*line == ' ' || *line == '\t') {
    ++line;
  }
  if (*line != '=') {
    return ConfLine::Ignored;
  }
  ++line;
  while (*line == ' ' || *line == '\t') {
    ++line;
  }

  size_t length = std::strlen(line);
  while (length > 0 && isBlank(line[length - 1])) {
    --length;
  }
  if (length == 0 || length > kMaxKeyChars || length + 1 > cap) {
    return ConfLine::BadKey;
  }
  for (size_t i = 0; i < length; ++i) {
    if (!isKeyChar(line[i])) {
      return ConfLine::BadKey;
    }
  }
  std::memcpy(key, line, length);
  key[length] = '\0';
  return ConfLine::Key;
}

bool keyMatches(const char *expected, const char *given) {
  if (expected == nullptr || given == nullptr) {
    return false;
  }
  const size_t expectedLength = std::strlen(expected);
  const size_t givenLength = std::strlen(given);
  unsigned char difference = static_cast<unsigned char>(expectedLength != givenLength ? 1 : 0);
  // Walk the expected key's length whatever was given, so timing reveals
  // neither a matching prefix nor (beyond its own length) the key.
  for (size_t i = 0; i < expectedLength; ++i) {
    const char other = i < givenLength ? given[i] : '\0';
    difference = static_cast<unsigned char>(difference | (expected[i] ^ other));
  }
  return difference == 0 && expectedLength > 0;
}

}  // namespace lab::pager
