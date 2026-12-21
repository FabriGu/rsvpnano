#pragma once

#include "lab/core/TinyText.h"

// Bar Crawl's on-screen strings (tiny font, at most 43 characters: one line
// inside the thumb inset). The canonical Lab strings are in lab/ui/LabText.h.
namespace lab::barcrawl::text {

// Footer hints.
constexpr char kHintStart[] = "TILT RIGHT END DOWN TO START";
constexpr char kHintPractice[] = "TILT RIGHT END DOWN TO PRACTICE";
constexpr char kHintAgain[] = "TILT RIGHT END DOWN TO RUN AGAIN";
constexpr char kHintPoke[] = "TAP TO POKE - PUSH THE BLOCK INTO THE SAW";
constexpr char kHintLava[] = "CROSS LAVA WHILE IT IS LOW";
constexpr char kHintPaused[] = "TAP TO RESUME - BOOT FOR LAB LIST";
// Footer notes: a confirmation (ink), degraded states and problems (accent).
constexpr char kNoteNoTap[] = "NO TAP NEEDED - TILT RIGHT END DOWN";
constexpr char kNoteNoSpeaker[] = "NO SPEAKER - WATCH THE FLASHES";
constexpr char kNoteNoClock[] = "CLOCK NOT SET - PRACTICE ONLY";
constexpr char kNoteSensNotSaved[] = "STORAGE ERROR - SENSITIVITY NOT SAVED";
constexpr char kNoteRunNotSaved[] = "STORAGE ERROR - RUN NOT SAVED";
constexpr char kNoteDailyNotSaved[] = "STORAGE ERROR - DAILY NOT SAVED";
constexpr char kNoteCannotResume[] = "NO MOTION DATA - CANNOT RESUME";
constexpr char kNoteSensorStale[] = "NO MOTION DATA - SENSOR STOPPED ANSWERING";
constexpr char kNoteLevelFirst[] = "LEVEL THE BAR, THEN TILT AGAIN";  // fits beside 7 marks
// Why a run is paused (pause header, right).
constexpr char kReasonSensor[] = "NO MOTION DATA";
constexpr char kReasonStall[] = "STALLED";
constexpr char kReasonStill[] = "BAR PUT DOWN";
constexpr char kReasonNoProgress[] = "NO PROGRESS";
constexpr char kReasonDnf[] = "QUIT SCORES DNF";

static_assert(core::tinyTextOk(kHintStart) && core::tinyTextOk(kHintPractice) &&
                  core::tinyTextOk(kHintAgain) && core::tinyTextOk(kHintPoke) &&
                  core::tinyTextOk(kHintLava) && core::tinyTextOk(kHintPaused),
              "tiny font, 43 characters");
static_assert(core::tinyTextOk(kNoteNoTap) && core::tinyTextOk(kNoteNoSpeaker) &&
                  core::tinyTextOk(kNoteNoClock) && core::tinyTextOk(kNoteSensNotSaved) &&
                  core::tinyTextOk(kNoteRunNotSaved) && core::tinyTextOk(kNoteDailyNotSaved) &&
                  core::tinyTextOk(kNoteCannotResume) && core::tinyTextOk(kNoteSensorStale) &&
                  core::tinyTextOk(kNoteLevelFirst),
              "tiny font, 43 characters");
static_assert(core::tinyTextOk(kReasonSensor) && core::tinyTextOk(kReasonStall) &&
                  core::tinyTextOk(kReasonStill) && core::tinyTextOk(kReasonNoProgress) &&
                  core::tinyTextOk(kReasonDnf),
              "tiny font, 43 characters");

}  // namespace lab::barcrawl::text
