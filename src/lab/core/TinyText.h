#pragma once

#include <cstddef>

// Compile-time checks for strings drawn with the tiny 5x7 font (canvasTinyText,
// lab::ui). Arduino-free so a mode can static_assert its own literals:
//
//   constexpr char kTitle[] = "BAR CRAWL";
//   static_assert(lab::core::tinyTextOk(kTitle), "tiny font");
//
// See docs/lab-style.md section 2.
namespace lab::core {

// Shared strings stay at 43 characters or fewer: that is one scale-2 line inside
// Bar Crawl's 60 px thumb inset, so they fit on every Lab screen.
constexpr size_t kTinyTextMaxChars = 43;

// The glyphs the tiny font draws (lower case counts: it is drawn as caps). The
// font also has an apostrophe, but the house style bans it ("TODAYS RUN", not
// "TODAY'S RUN"), so it is rejected here. Anything else draws "?".
constexpr bool isTinyGlyph(char c) {
  if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
    return true;
  }
  switch (c) {
    case ' ': case '!': case '"': case '#': case '%': case '&': case '(': case ')':
    case '*': case '+': case ',': case '-': case '.': case '/': case ':': case ';':
    case '?': case '<': case '>': case '_':
      return true;
    default:
      return false;
  }
}

// True when every character is a tiny glyph and the text is at most maxChars.
constexpr bool tinyTextOk(const char *text, size_t maxChars = kTinyTextMaxChars) {
  if (text == nullptr) {
    return false;
  }
  size_t length = 0;
  for (; text[length] != '\0'; ++length) {
    if (length >= maxChars || !isTinyGlyph(text[length])) {
      return false;
    }
  }
  return true;
}

}  // namespace lab::core
