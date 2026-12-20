#pragma once

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <new>

namespace lab::keepsake {

// Keepsakes' working buffers (a whole index line, a parsed keep) are a few
// kilobytes each. They live in PSRAM, allocated on first use and kept, so the
// internal heap that Wi-Fi and TLS need is not touched. Returns nullptr (after
// saying so on Serial) when there is no memory; callers report that on screen.
template <typename T>
T *allocateBuffers(const char *what) {
  void *memory = heap_caps_calloc(1, sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (memory == nullptr) {
    memory = heap_caps_calloc(1, sizeof(T), MALLOC_CAP_8BIT);
  }
  if (memory == nullptr) {
    Serial.printf("[keepsake] out of memory: %u bytes for %s\n", static_cast<unsigned>(sizeof(T)), what);
    return nullptr;
  }
  return new (memory) T();
}

}  // namespace lab::keepsake
