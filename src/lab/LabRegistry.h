#pragma once

#include <cstddef>

#include "lab/LabMode.h"

namespace lab {

// The rows of the Lab list, in order. Written once by the foundation.
size_t modeCount();
Mode *modeAt(size_t index);         // nullptr when out of range
Mode *findMode(const char *modeId);  // nullptr when unknown or empty

}  // namespace lab
