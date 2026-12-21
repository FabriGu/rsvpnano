#include "lab/pager/PagerNet.h"

#include <ESPmDNS.h>
#include <WiFi.h>

namespace lab::pager {

bool PagerNet::connect(const String &ssid, const String &password,
                       const net::WifiProgress &progress) {
  ssid_ = ssid;
  password_ = password;
  started_ = true;
  serverUp_ = false;
  mdnsUp_ = false;
  ip_ = "";
  const bool connected = net::connectStation(ssid, password, progress);
  // Start "down" either way: the first update() primes the timer with its own
  // clock, then sees the link (if there is one) come up and starts the
  // services in one place.
  timerPrimed_ = false;
  if (!connected) {
    Serial.printf("[pager-net] could not join %s\n", ssid.c_str());
  }
  return connected;
}

void PagerNet::bringUpServices(WebServer &server) {
  ip_ = WiFi.localIP().toString();
  if (!serverUp_) {
    server.begin(kHttpPort);
    // Without this handleClient() sleeps 1 ms on every idle loop.
    server.enableDelay(false);
    serverUp_ = true;
  }
  if (mdnsUp_) {
    MDNS.end();
    mdnsUp_ = false;
  }
  mdnsUp_ = MDNS.begin(kHostName);
  if (mdnsUp_) {
    MDNS.addService("http", "tcp", kHttpPort);
  } else {
    // Not fatal: the address is always on the idle screen.
    Serial.println("[pager-net] mDNS did not start; use the IP address");
  }
  Serial.printf("[pager-net] online ip=%s mdns=%s.local(%s) rssi=%d\n", ip_.c_str(), kHostName,
                mdnsUp_ ? "ok" : "failed", static_cast<int>(WiFi.RSSI()));
}

void PagerNet::update(WebServer &server, uint32_t nowMs) {
  if (!started_) {
    return;
  }
  if (!timerPrimed_) {
    timer_.reset(false, nowMs);
    timerPrimed_ = true;
  }
  switch (timer_.step(WiFi.status() == WL_CONNECTED, nowMs)) {
    case ReconnectTimer::Action::Retry:
      Serial.printf("[pager-net] offline for %lu ms; joining %s again (try %lu)\n",
                    static_cast<unsigned long>(kReconnectAfterMs), ssid_.c_str(),
                    static_cast<unsigned long>(timer_.attempts()));
      WiFi.disconnect();
      WiFi.begin(ssid_.c_str(), password_.c_str());
      break;
    case ReconnectTimer::Action::Reconnected:
      bringUpServices(server);
      break;
    case ReconnectTimer::Action::None:
    default:
      break;
  }
  if (serverUp_) {
    server.handleClient();
  }
}

void PagerNet::stop(WebServer &server) {
  if (!started_) {
    return;
  }
  started_ = false;
  if (serverUp_) {
    server.stop();
    serverUp_ = false;
  }
  if (mdnsUp_) {
    MDNS.end();
    mdnsUp_ = false;
  }
  net::disconnect();
  password_ = "";
  Serial.println("[pager-net] stopped");
}

int PagerNet::rssi() const { return online() ? static_cast<int>(WiFi.RSSI()) : 0; }

}  // namespace lab::pager
