#pragma once

#include <vector>

#include "display/DisplayManager.h"
#include "input/Input.h"
#include "lab/core/TouchGesture.h"

namespace lab {

// A list inside a mode that looks and behaves like the app menus: a vertical
// swipe of at least 40 px moves one row (wrapping), a tap selects the row.
class ListMenu {
 public:
  enum class Action : uint8_t { None, Moved, Selected };

  void setItems(std::vector<String> items, size_t selected = 0) {
    items_ = std::move(items);
    selected_ = items_.empty() ? 0 : (selected < items_.size() ? selected : items_.size() - 1);
    tracker_.cancel();
  }
  // Changes one row's text (a toggle) without moving the selection.
  void setItem(size_t index, const String &text) {
    if (index < items_.size()) {
      items_[index] = text;
    }
  }
  size_t selected() const { return selected_; }
  size_t count() const { return items_.size(); }

  // Feed every touch event; redraw on Moved, act on selected() on Selected.
  Action onTouch(const Input::Event &event, uint32_t nowMs) {
    if (!Input::isTouchEvent(event) || items_.empty()) {
      return Action::None;
    }
    if (event.gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
      return Action::None;
    }
    if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
      return Action::None;
    }
    if (!Input::isTouchReleaseGesture(event.gesture) || !tracker_.active()) {
      return Action::None;
    }
    const core::TouchGesture gesture = tracker_.release(event.x, event.y, nowMs);
    if (gesture.isVSwipe) {
      // Same direction as the app menus (App::applyMenuTouchGesture): a swipe
      // up selects the previous row, a swipe down the next one.
      const size_t count = items_.size();
      selected_ = gesture.dy < 0 ? (selected_ + count - 1) % count : (selected_ + 1) % count;
      return Action::Moved;
    }
    return gesture.isTap ? Action::Selected : Action::None;
  }

  void render(DisplayManager &display) const { display.renderMenu(items_, selected_); }

 private:
  std::vector<String> items_;
  size_t selected_ = 0;
  core::TouchTracker tracker_;
};

}  // namespace lab
