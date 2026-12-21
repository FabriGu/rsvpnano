#pragma once

#include <cstdint>

#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

// When to ask the radio to join again. The Pager owns reconnection (the
// firmware turns the SDK's auto-reconnect off): after kReconnectAfterMs
// without a link it retries, and again every kReconnectAfterMs while down.
class ReconnectTimer {
 public:
  enum class Action : uint8_t {
    None,
    Retry,        // call WiFi.disconnect() + WiFi.begin() now
    Reconnected,  // the link is back: restart mDNS
  };

  void reset(bool connected, uint32_t nowMs) {
    connected_ = connected;
    downSinceMs_ = nowMs;
    attempts_ = 0;
    reconnects_ = 0;
  }

  Action step(bool connected, uint32_t nowMs) {
    if (connected) {
      if (connected_) {
        return Action::None;
      }
      connected_ = true;
      ++reconnects_;
      return Action::Reconnected;
    }
    if (connected_) {
      connected_ = false;
      downSinceMs_ = nowMs;
      return Action::None;
    }
    if (elapsedMs(nowMs, downSinceMs_) >= kReconnectAfterMs) {
      downSinceMs_ = nowMs;  // the next attempt waits a full period again
      ++attempts_;
      return Action::Retry;
    }
    return Action::None;
  }

  bool connected() const { return connected_; }
  uint32_t attempts() const { return attempts_; }      // retries started
  uint32_t reconnects() const { return reconnects_; }  // times the link came back

 private:
  bool connected_ = false;
  uint32_t downSinceMs_ = 0;
  uint32_t attempts_ = 0;
  uint32_t reconnects_ = 0;
};

}  // namespace lab::pager
