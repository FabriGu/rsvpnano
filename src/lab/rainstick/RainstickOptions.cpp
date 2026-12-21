#include "lab/rainstick/RainstickOptions.h"

#include "lab/rainstick/core/RainSynth.h"
#include "lab/rainstick/core/RainstickTuning.h"
#include "lab/ui/LabUi.h"

namespace lab::rainstick {

namespace {

constexpr const char *kTimerLabels[kTimerSettings] = {"Off", "5M", "10M", "25M"};

std::vector<String> rows(uint8_t material, uint8_t timerIndex) {
  return {String("Sound: ") + kMaterials[material % kMaterialCount].name,
          String("Timer: ") + kTimerLabels[timerIndex % kTimerSettings], "Back"};
}

}  // namespace

void RainstickOptions::open(uint8_t material, uint8_t timerIndex, uint32_t nowMs) {
  menu_.setItems(rows(material, timerIndex), 0);
  tracker_.cancel();
  guard_.screenChanged(nowMs);
}

void RainstickOptions::setValues(uint8_t material, uint8_t timerIndex) {
  menu_.setItems(rows(material, timerIndex), menu_.selected());
}

RainstickOptions::Action RainstickOptions::onTouch(const Input::Event &event, uint32_t nowMs) {
  core::TouchGesture gesture;
  if (event.gesture == Input::Gesture::TouchStart) {
    tracker_.start(event.x, event.y, nowMs);
  } else if (event.gesture == Input::Gesture::TouchMove) {
    tracker_.move(event.x, event.y);
  } else if (Input::isTouchReleaseGesture(event.gesture)) {
    gesture = tracker_.release(event.x, event.y, nowMs);
  }
  const ListMenu::Action action = menu_.onTouch(event, nowMs);
  if (action == ListMenu::Action::Moved) {
    return Action::Moved;
  }
  if (action != ListMenu::Action::Selected || !core::isDeliberateTap(gesture) || !guard_.accepts(nowMs)) {
    return Action::None;
  }
  switch (menu_.selected()) {
    case 0:
      return Action::Sound;
    case 1:
      return Action::Timer;
    default:
      return Action::Back;
  }
}

void RainstickOptions::render(DisplayManager &display, const String &note) {
  menu_.render(display);
  if (!note.isEmpty()) {
    ui::footerNote(display, note, true);
    display.canvasFlushBand(ui::kFooterTop, ui::kScreenH);
  }
}

}  // namespace lab::rainstick
