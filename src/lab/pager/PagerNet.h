#pragma once

#include <Arduino.h>
#include <WebServer.h>

#include "lab/pager/core/ReconnectTimer.h"
#include "net/WifiConnection.h"

namespace lab::pager {

constexpr const char *kHostName = "rsvp-bar";  // rsvp-bar.local
constexpr uint16_t kHttpPort = 80;

// Wi-Fi station, mDNS and the HTTP server for one Pager session.
//
// The firmware's net::connectStation turns the SDK's auto-reconnect off, so
// this class owns reconnection: when the link has been down for
// kReconnectAfterMs it asks the radio to join again, without blocking, and
// keeps asking at that interval. When the link comes back mDNS is restarted
// (it does not survive a reconnect) and, the first time, the server is started.
class PagerNet {
 public:
  // Joins the network. Blocks for up to 15 s (net::connectStation). Returns
  // whether it is connected; either way the radio is now on and this class
  // owns it until stop().
  bool connect(const String &ssid, const String &password, const net::WifiProgress &progress);

  // Every loop, with the loop's one clock: reconnect state machine, then server.handleClient(). No delays
  // of its own, but the pinned WebServer reads a whole request before it
  // returns: a client that stalls mid-request holds the loop for up to 5 s
  // (docs/lab/pager.md, "Known limits").
  void update(WebServer &server, uint32_t nowMs);

  // Idempotent: server, mDNS and radio off.
  void stop(WebServer &server);

  bool online() const { return started_ && timer_.connected(); }
  bool mdnsUp() const { return mdnsUp_; }
  // The last address the bar had ("" until the first connection).
  const String &ip() const { return ip_; }
  int rssi() const;
  // Times the link came back after a drop (the first connection is not one).
  uint32_t reconnects() const { return timer_.reconnects() > 0 ? timer_.reconnects() - 1 : 0; }
  uint32_t retries() const { return timer_.attempts(); }

 private:
  void bringUpServices(WebServer &server);

  ReconnectTimer timer_;
  String ssid_;
  String password_;
  String ip_;
  bool started_ = false;
  bool timerPrimed_ = false;  // the first update() starts the reconnect clock
  bool serverUp_ = false;
  bool mdnsUp_ = false;
};

}  // namespace lab::pager
