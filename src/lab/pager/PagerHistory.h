#pragma once

#include <Arduino.h>

#include "input/Input.h"
#include "lab/LabListMenu.h"
#include "lab/LabMode.h"
#include "lab/core/TouchGesture.h"
#include "lab/pager/PagerSession.h"

// The options and history list (a vertical swipe opens it): messages newest
// first, then "Do not disturb", "Auto-start", "Clear all", "Face-down" (learn
// which side is up again) and "Back". It opens
// on the newest message. Toggles and "Clear all" need a deliberate tap (the
// ListMenu cannot say how long a tap was, so a tracker watches the same
// touches); "Clear all" asks once more for kConfirmTimeoutMs.
namespace lab::pager {

class PagerHistory {
 public:
  enum class Result : uint8_t {
    None,
    Close,   // Back, Clear all done
    Replay,  // a message row: replayId() is the message
  };

  void open(Host &host, PagerSession &session, const char *modeId, uint32_t nowMs);
  // Feed every touch while open; redraws itself when something changed.
  Result onTouch(Host &host, PagerSession &session, const Input::Event &event, uint32_t nowMs);
  // Every loop while open: an unanswered "Clear all" goes back to normal.
  // True when the list has been idle for kHistoryIdleCloseMs.
  bool tick(Host &host, uint32_t nowMs);
  void render(DisplayManager &display) const { menu_.render(display); }
  uint16_t replayId() const { return replayId_; }

  static bool autoStartOn(Host &host, const char *modeId);

 private:
  String dndRow(const PagerSession &session) const;
  String autoStartRow(Host &host) const;
  String faceDownRow(const PagerSession &session) const;
  void cancelConfirm(Host &host);

  ListMenu menu_;
  core::TouchTracker tracker_;
  const char *modeId_ = "";
  uint16_t ids_[kHistorySize] = {};
  size_t messageRows_ = 0;
  uint16_t replayId_ = 0;
  bool confirming_ = false;
  uint32_t confirmMs_ = 0;
  uint32_t lastTouchMs_ = 0;
};

}  // namespace lab::pager
