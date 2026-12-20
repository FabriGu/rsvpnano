#include "lab/LabRegistry.h"

#include <cstring>

#include "lab/LabModes.h"

namespace lab {

namespace {

using ModeFactory = Mode &(*)();

constexpr ModeFactory kModes[] = {
    rainstickMode, barCrawlMode, lightBrushMode, pagerMode, keepsakeMode, motionCheckMode,
};
constexpr size_t kModeCount = sizeof(kModes) / sizeof(kModes[0]);

}  // namespace

size_t modeCount() { return kModeCount; }

Mode *modeAt(size_t index) { return index < kModeCount ? &kModes[index]() : nullptr; }

Mode *findMode(const char *modeId) {
  if (modeId == nullptr || modeId[0] == '\0') {
    return nullptr;
  }
  for (size_t i = 0; i < kModeCount; ++i) {
    Mode &mode = kModes[i]();
    if (std::strcmp(mode.id(), modeId) == 0) {
      return &mode;
    }
  }
  return nullptr;
}

}  // namespace lab
