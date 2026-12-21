#include "lab/pager/core/StatusJson.h"

namespace lab::pager {

void writeStatusJson(TextBuf &json, const StatusHeader &header, const MeterBoard &meters,
                     const AskState &ask, uint32_t nowMs) {
  json.addf("{\"unread\":%u,\"waiting\":%u,\"view\":\"%s\",\"dnd\":%s,\"faceDown\":%s,",
            header.unread, header.waiting, header.view, header.dnd ? "true" : "false",
            header.faceDown ? "true" : "false");
  json.addf("\"clock\":%s,\"log\":\"%s\",\"meters\":[", header.clock ? "true" : "false",
            header.log);
  for (size_t i = 0; i < kMaxMeters; ++i) {
    const Lane *lane = meters.displayLane(i);
    if (lane == nullptr) {
      break;
    }
    json.add(i == 0 ? "{\"id\":" : ",{\"id\":");
    json.addJsonString(lane->id);
    json.add(",\"label\":");
    json.addJsonString(lane->label);
    json.add(",\"note\":");
    json.addJsonString(lane->note);
    json.addf(",\"state\":\"%s\",\"elapsedS\":%lu,\"stale\":%s", laneStateName(lane->state),
              static_cast<unsigned long>(MeterBoard::elapsedSeconds(*lane, nowMs)),
              MeterBoard::isStale(*lane, nowMs) ? "true" : "false");
    if (lane->determinate) {
      // %g: a max of 1e30 is 5 characters, not 34.
      json.addf(",\"v\":%g,\"max\":%g,\"percent\":%d", static_cast<double>(lane->value),
                static_cast<double>(lane->max), MeterBoard::percent(*lane));
      uint32_t eta = 0;
      if (MeterBoard::etaSeconds(*lane, nowMs, eta)) {
        json.addf(",\"etaS\":%lu", static_cast<unsigned long>(eta));
      }
    }
    json.add("}");
  }
  json.add("],\"ask\":");
  if (ask.status() == AskStatus::None) {
    json.add("null");
  } else {
    json.addf("{\"id\":%u,\"state\":\"%s\",\"remainingS\":%lu,\"q\":", static_cast<unsigned>(ask.id()),
              askStatusName(ask.status()), static_cast<unsigned long>(ask.remainingSeconds(nowMs)));
    json.addJsonString(ask.question());
    json.add(",\"a\":");
    json.addJsonString(ask.option(0));
    json.add(",\"b\":");
    json.addJsonString(ask.option(1));
    json.add(",\"answer\":");
    json.addJsonString(ask.answer());
    json.add("}");
  }
  json.add("}");
}

}  // namespace lab::pager
