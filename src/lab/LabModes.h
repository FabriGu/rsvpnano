#pragma once

#include "lab/LabMode.h"

// Entry points. Each is defined in exactly one file, owned by one pick (see
// src/lab/README.md); the registry and the App only ever call these.
namespace lab {

Mode &rainstickMode();    // src/lab/rainstick/RainstickMode.cpp
Mode &barCrawlMode();     // src/lab/barcrawl/BarCrawlMode.cpp
Mode &lightBrushMode();   // src/lab/lightbrush/LightBrushMode.cpp
Mode &pagerMode();        // src/lab/pager/PagerMode.cpp
Mode &keepsakeMode();     // src/lab/keepsake/KeepsakeMode.cpp
Mode &motionCheckMode();  // src/lab/motioncheck/MotionCheckMode.cpp (foundation)

ReaderHook &keepsakeReaderHook();    // src/lab/keepsake/KeepsakeMode.cpp
StandbyFace &keepsakeStandbyFace();  // src/lab/keepsake/KeepsakeMode.cpp

}  // namespace lab
