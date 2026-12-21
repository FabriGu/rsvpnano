#include "lab/keepsake/KeepsakeOptions.h"

#include "lab/core/TinyText.h"
#include "lab/hal/LabSound.h"
#include "lab/keepsake/KeepsakePrefs.h"
#include "lab/ui/LabUi.h"

namespace lab::keepsake {

namespace {

enum OptionRow : size_t { OptionShake, OptionKnock, OptionSound, OptionBack, OptionCount };
constexpr const char *kKeys[] = {kPrefCapture, kPrefKnock, kPrefSound};
constexpr const char *kNames[] = {"Shake to keep: ", "Knock to keep: ", "Keep sound: "};
constexpr char kNotSaved[] = "NOT SAVED - STORAGE ERROR";
constexpr char kNeedsShake[] = "NEEDS SHAKE TO KEEP";
static_assert(core::tinyTextOk(kNotSaved) && core::tinyTextOk(kNeedsShake), "tiny font");

String label(Preferences &prefs, size_t row) {
  if (row >= OptionBack) {
    return "Back";
  }
  return String(kNames[row]) + (prefs.getBool(kKeys[row], true) ? "On" : "Off");
}

}  // namespace

void playCue(bool soundOn, core::Cue c) {
  if (!soundOn) {
    return;
  }
  if (c == core::Cue::Tick || c == core::Cue::Confirm) {
    sound::clear();
  }
  sound::cue(c);
}

void KeepsakeOptions::open(Preferences &prefs) {
  std::vector<String> items;
  for (size_t row = 0; row < OptionCount; ++row) {
    items.push_back(label(prefs, row));
  }
  menu_.setItems(std::move(items), 0);
  note_.clear();
}

bool KeepsakeOptions::onTouch(Preferences &prefs, const Input::Event &event,
                              const core::TouchGesture *release, bool tapOk, uint32_t nowMs,
                              DisplayManager &d) {
  const ListMenu::Action action = menu_.onTouch(event, nowMs);
  const bool sound = prefs.getBool(kPrefSound, true);
  if (action == ListMenu::Action::Moved) {
    playCue(sound, core::Cue::Tick);
    render(d);
    return true;
  }
  if (action != ListMenu::Action::Selected || !tapOk) {
    return true;
  }
  const size_t row = menu_.selected();
  if (row >= OptionBack) {
    return false;
  }
  if (release == nullptr || !core::isDeliberateTap(*release)) {
    return true;  // a setting changes on a quick tap only
  }
  const char *key = kKeys[row];
  note_.clear();
  if (prefs.putBool(key, !prefs.getBool(key, true)) == 0) {
    Serial.printf("[keepsake] could not save %s\n", key);
    playCue(sound, core::Cue::Error);
    note_.show(kNotSaved, NoteTone::Accent, ui::kProblemNoteMs);
  } else {
    playCue(prefs.getBool(kPrefSound, true), core::Cue::Confirm);
    if (row == OptionKnock && !prefs.getBool(kPrefCapture, true)) {
      note_.show(kNeedsShake, NoteTone::Dim, ui::kProblemNoteMs);  // ks_on is the master switch
    }
  }
  menu_.setItem(row, label(prefs, row));
  render(d);
  return true;
}

void KeepsakeOptions::update(uint32_t nowMs, DisplayManager &d) {
  if (note_.expired(nowMs)) {
    render(d);
  }
}

void KeepsakeOptions::render(DisplayManager &d) {
  menu_.render(d);
  d.canvasFillRect(0, ui::kFooterTop, ui::kScreenW, ui::kScreenH - ui::kFooterTop, d.themeBackground());
  if (note_.active()) {
    drawFooterNote(d, note_.text, note_.tone);
  }
  d.canvasFlushBand(ui::kFooterTop, ui::kScreenH);
}

}  // namespace lab::keepsake
