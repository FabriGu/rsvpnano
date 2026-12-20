#pragma once

#include <cstddef>

#include "lab/pager/core/PagerTuning.h"

// application/x-www-form-urlencoded decoding into fixed buffers.
//
// The WebServer decodes query strings and form bodies itself, but it hands a
// body through untouched as "plain" whenever the Content-Type is not the form
// type. Clients that post "msg=hello%20world" with no Content-Type (Python
// requests with a str body, a hand-written socket) land there, and without
// this the bar would show the raw "msg=hello%20world".
namespace lab::pager {

// Decodes %XX and '+' from in[0 .. inLen) into `out`. Output is clamped to
// maxChars bytes (and to cap - 1) and always terminated. Returns false, with
// `out` empty, when an escape is malformed ("%", "%4", "%zz") or decodes to
// NUL. Never reads past inLen.
bool urlDecode(const char *in, size_t inLen, char *out, size_t cap,
               size_t maxChars = kMaxMessageChars);

// Finds `key` in a form body ("a=1&msg=hi+there") and decodes its value.
// Returns false when the key is absent or its value is malformed.
bool formField(const char *body, const char *key, char *out, size_t cap,
               size_t maxChars = kMaxMessageChars);

// True when `body` begins with "<key>=": the cheap test for "this plain body
// is really a form".
bool startsWithField(const char *body, const char *key);

}  // namespace lab::pager
