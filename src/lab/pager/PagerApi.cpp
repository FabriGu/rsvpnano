#include "lab/pager/PagerApi.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/core/AccessKey.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/UrlCodec.h"
#include "text/LatinText.h"

namespace lab::pager::api {

namespace {

constexpr const char *kTextPlain = "text/plain";
constexpr const char *kJson = "application/json";
// Why an empty /say is a 400 with instructions: the pinned Arduino-ESP32
// 2.0.9 WebServer drops a form-encoded body that has no '=', so a bare
// `curl -d hello` delivers nothing at all.
constexpr const char *kSayHint =
    "send -H 'Content-Type: text/plain' --data-binary TEXT, or msg=TEXT";
constexpr const char *kEndpoints =
    "POST /say  GET|POST /meter  POST /ask  GET /answer  GET /status  GET /debug  GET /";

WebServer *gServer = nullptr;
PagerSession *gSession = nullptr;
PagerNet *gNet = nullptr;

// Handlers run one at a time on the main loop, deep inside the WebServer's
// call stack, so their working buffers are static rather than on that stack.
char gText[kMaxMessageChars + 1];
char gFormValue[kMaxBodyBytes + 1];
char gReply[1792];

bool storageByte(uint32_t codepoint, uint8_t &byte) {
  return LatinText::storageByteForCodepoint(codepoint, byte);
}

size_t fold(const char *in, char *out, size_t cap, size_t maxChars) {
  return foldText(in, out, cap, maxChars, storageByte);
}

void sendText(int code, const char *text) { gServer->send(code, kTextPlain, text); }

// Every handler starts here: the optional shared key, then the body limit.
// (The body has already been read by the time a handler runs: the pinned
// WebServer has no hook to refuse it earlier.)
bool admit() {
  if (gSession->accessKey[0] != '\0') {
    const String given = gServer->arg("k");
    if (!keyMatches(gSession->accessKey, given.c_str())) {
      sendText(401, "unauthorized: add k=KEY (the key is in /config/pager.conf on the card)");
      return false;
    }
  }
  if (gServer->clientContentLength() > static_cast<int>(kMaxBodyBytes) ||
      gServer->arg("plain").length() > kMaxBodyBytes) {
    sendText(413, "body too large (2048 bytes at most; text is clamped to 500 characters)");
    return false;
  }
  return true;
}

bool requirePost() {
  if (gServer->method() == HTTP_POST) {
    return true;
  }
  sendText(405, "use POST");
  return false;
}

// Strict number parsing: the whole argument must be a finite number.
bool parseNumber(const String &text, float &value) {
  if (text.length() == 0) {
    return false;
  }
  char *end = nullptr;
  const float parsed = std::strtof(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !std::isfinite(parsed)) {
    return false;
  }
  value = parsed;
  return true;
}

bool parseUnsigned(const String &text, uint32_t &value) {
  if (text.length() == 0 || text.length() > 9) {
    return false;
  }
  uint32_t parsed = 0;
  for (size_t i = 0; i < text.length(); ++i) {
    if (text[i] < '0' || text[i] > '9') {
      return false;
    }
    parsed = parsed * 10u + static_cast<uint32_t>(text[i] - '0');
  }
  value = parsed;
  return true;
}

// ---------------------------------------------------------------------------
// POST /say
// ---------------------------------------------------------------------------

void handleSay() {
  if (!admit() || !requirePost()) {
    return;
  }
  const String plain = gServer->arg("plain");
  String contentType = gServer->header("Content-Type");
  contentType.toLowerCase();

  // A body the server passed through as "plain" is the message, unless it is
  // a form that arrived without the form Content-Type (see UrlCodec.h).
  const bool plainIsForm = plain.length() > 0 && !contentType.startsWith("text/") &&
                           formField(plain.c_str(), "msg", gFormValue, sizeof(gFormValue), kMaxBodyBytes);
  const String msgArg = gServer->arg("msg");
  const char *source = plainIsForm ? gFormValue : (plain.length() > 0 ? plain.c_str() : msgArg.c_str());
  if (fold(source, gText, sizeof(gText), kMaxMessageChars) == 0) {
    sendText(400, kSayHint);
    return;
  }

  // Options come from the query string or the form; a mis-typed form body
  // keeps them next to its msg.
  auto option = [&](const char *name, char *out, size_t cap, size_t maxChars) {
    char raw[96];
    if (plainIsForm && formField(plain.c_str(), name, raw, sizeof(raw), sizeof(raw) - 1) &&
        raw[0] != '\0') {
      return fold(raw, out, cap, maxChars);
    }
    return fold(gServer->arg(name).c_str(), out, cap, maxChars);
  };

  Priority priority = Priority::Normal;
  char priorityText[12];
  if (option("p", priorityText, sizeof(priorityText), sizeof(priorityText) - 1) > 0 &&
      !parsePriority(priorityText, priority)) {
    sendText(400, "p must be quiet, normal or urgent");
    return;
  }

  char title[kMaxTitleChars + 1];
  char from[kMaxTitleChars + 1];
  option("t", title, sizeof(title), kMaxTitleChars);
  option("from", from, sizeof(from), kMaxTitleChars);
  char heading[kMaxTitleChars + 1];
  if (from[0] != '\0' && title[0] != '\0') {
    TextBuf joined(heading, sizeof(heading));
    joined.add(from);
    joined.add(": ");
    joined.add(title);
  } else {
    copyText(heading, sizeof(heading), from[0] != '\0' ? from : title);
  }

  gSession->presenter.postMessage(priority, heading, gText, millis(), lab::clock::epochUtc());
  sendText(200, "OK");
}

// ---------------------------------------------------------------------------
// GET|POST /meter
// ---------------------------------------------------------------------------

void handleMeter() {
  if (!admit()) {
    return;
  }
  char id[kMaxIdChars + 1];
  char label[kMaxLabelChars + 1];
  char note[kMaxNoteChars + 1];
  MeterUpdate update;
  if (fold(gServer->arg("id").c_str(), id, sizeof(id), kMaxIdChars) == 0) {
    sendText(400, "id is required, e.g. /meter?id=train&v=14&max=50");
    return;
  }
  update.id = id;
  if (gServer->hasArg("label") && fold(gServer->arg("label").c_str(), label, sizeof(label), kMaxLabelChars) > 0) {
    update.label = label;
  }
  if (gServer->hasArg("note")) {
    fold(gServer->arg("note").c_str(), note, sizeof(note), kMaxNoteChars);
    update.note = note;  // an empty note clears it
  }
  if (gServer->hasArg("v")) {
    if (!parseNumber(gServer->arg("v"), update.value)) {
      sendText(400, "v is not a number");
      return;
    }
    update.hasValue = true;
    update.remove = update.value == -1.0f;
  }
  if (gServer->hasArg("max")) {
    if (!parseNumber(gServer->arg("max"), update.max)) {
      sendText(400, "max is not a number");
      return;
    }
    update.hasMax = true;
  }
  if (gServer->hasArg("state")) {
    if (!parseLaneState(gServer->arg("state").c_str(), update.state)) {
      sendText(400, "state must be running, waiting, done or failed");
      return;
    }
    update.hasState = true;
  }

  const MeterResult result = gSession->presenter.updateMeter(update, millis());
  switch (result.outcome) {
    case MeterOutcome::Invalid:
      sendText(400, result.reason);
      return;
    case MeterOutcome::NotFound:
      sendText(404, "no lane with that id");
      return;
    default:
      sendText(200, "OK");
      return;
  }
}

// ---------------------------------------------------------------------------
// POST /ask, GET /answer
// ---------------------------------------------------------------------------

void handleAsk() {
  if (!admit() || !requirePost()) {
    return;
  }
  char question[kMaxQuestionChars + 1];
  char optionA[kMaxOptionChars + 1];
  char optionB[kMaxOptionChars + 1];
  if (fold(gServer->arg("q").c_str(), question, sizeof(question), kMaxQuestionChars) == 0) {
    sendText(400, "q is required, e.g. /ask?q=SHIP+IT&a=YES&b=NO&t=120");
    return;
  }
  if (fold(gServer->arg("a").c_str(), optionA, sizeof(optionA), kMaxOptionChars) == 0) {
    copyText(optionA, sizeof(optionA), "YES");
  }
  if (fold(gServer->arg("b").c_str(), optionB, sizeof(optionB), kMaxOptionChars) == 0) {
    copyText(optionB, sizeof(optionB), "NO");
  }
  uint32_t timeoutS = kAskDefaultTimeoutS;
  if (gServer->hasArg("t") && !parseUnsigned(gServer->arg("t"), timeoutS)) {
    sendText(400, "t must be a number of seconds");
    return;
  }

  const uint16_t id = gSession->presenter.startAsk(question, optionA, optionB, timeoutS, millis());
  if (id == 0) {
    sendText(409, "a question is already waiting for an answer");
    return;
  }
  TextBuf reply(gReply, sizeof(gReply));
  reply.addf("{\"id\":%u}", static_cast<unsigned>(id));
  gServer->send(200, kJson, reply.c_str());
}

void handleAnswer() {
  if (!admit()) {
    return;
  }
  uint32_t id = 0;
  if (!parseUnsigned(gServer->arg("id"), id) || id > 0xFFFFu) {
    sendText(400, "id is required: the number /ask returned");
    return;
  }
  const AskState &ask = gSession->ask;
  const AskStatus status = ask.statusFor(static_cast<uint16_t>(id));
  TextBuf reply(gReply, sizeof(gReply));
  if (status == AskStatus::None) {
    // Not the current question: it was replaced by a newer one, or the Pager restarted.
    gServer->send(404, kJson, "{\"state\":\"unknown\",\"answer\":\"\",\"side\":-1}");
    return;
  }
  reply.addf("{\"state\":\"%s\",\"answer\":", askStatusName(status));
  reply.addJsonString(status == AskStatus::Answered ? ask.answer() : "");
  // side: 0 = option A, 1 = option B, -1 = none. Scripts compare this, not the
  // text (which was folded to what the fonts can draw).
  reply.addf(",\"side\":%d}", status == AskStatus::Answered ? ask.chosen() : -1);
  gServer->send(200, kJson, reply.c_str());
}

// ---------------------------------------------------------------------------
// GET /status, GET /debug, GET /
// ---------------------------------------------------------------------------

void handleStatus() {
  if (!admit()) {
    return;
  }
  const uint32_t nowMs = millis();
  PagerSession &session = *gSession;
  TextBuf json(gReply, sizeof(gReply));
  json.addf("{\"unread\":%u,\"waiting\":%u,\"view\":\"%s\",\"dnd\":%s,\"faceDown\":%s,",
            static_cast<unsigned>(session.queue.unreadCount()),
            static_cast<unsigned>(session.queue.pendingCount()), viewName(session.presenter.view()),
            session.presenter.dnd() ? "true" : "false",
            session.presenter.faceDown() ? "true" : "false");
  json.addf("\"clock\":%s,\"log\":\"%s\",\"meters\":[", lab::clock::valid() ? "true" : "false",
            log::statusText());
  for (size_t i = 0; i < kMaxMeters; ++i) {
    const Lane *lane = session.meters.displayLane(i);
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
      json.addf(",\"v\":%.3f,\"max\":%.3f,\"percent\":%d", static_cast<double>(lane->value),
                static_cast<double>(lane->max), MeterBoard::percent(*lane));
      uint32_t eta = 0;
      if (MeterBoard::etaSeconds(*lane, nowMs, eta)) {
        json.addf(",\"etaS\":%lu", static_cast<unsigned long>(eta));
      }
    }
    json.add("}");
  }
  json.add("],\"ask\":");
  const AskState &ask = session.ask;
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
  if (json.truncated()) {
    // Cannot happen with the field limits in PagerTuning.h; never send half a document.
    gServer->send(500, kTextPlain, "status did not fit its buffer");
    return;
  }
  gServer->send(200, kJson, json.c_str());
}

// Plain "name: value" lines, for bringing the bar up with nothing but curl.
void handleDebug() {
  if (!admit()) {
    return;
  }
  PagerSession &session = *gSession;
  MotionSensor &sensor = MotionSensor::instance();
  TextBuf out(gReply, sizeof(gReply));
  if (session.haveSample) {
    out.addf("accel_g: %.3f %.3f %.3f\n", static_cast<double>(session.lastSample.ax),
             static_cast<double>(session.lastSample.ay), static_cast<double>(session.lastSample.az));
    out.addf("accel_age_ms: %lu\n", static_cast<unsigned long>(millis() - session.lastSample.tMs));
  } else {
    out.add("accel_g: no sample yet\n");
  }
  out.addf("imu: %s\n", session.imuOk ? "ok" : "missing");
  out.addf("imu_rate_hz: %.1f\n", static_cast<double>(sensor.measuredRateHz()));
  out.addf("flip: %s\n", !session.flip.calibrated() ? "not calibrated (pg_zsign unset)"
                         : (session.flip.faceDown() ? "face-down" : "face-up"));
  out.addf("flip_z_sign: %d\n", static_cast<int>(session.flip.zSign()));
  out.addf("raise_hp_g: %.3f\n", static_cast<double>(session.raise.lastHighPassG()));
  out.addf("view: %s\n", viewName(session.presenter.view()));
  out.addf("dnd: %s\n", session.presenter.manualDnd() ? "menu" : (session.presenter.faceDown() ? "face-down" : "off"));
  out.addf("online: %s\n", gNet->online() ? "yes" : "no");
  out.addf("ip: %s\n", gNet->ip().c_str());
  out.addf("mdns: %s\n", gNet->mdnsUp() ? "ok" : "failed");
  out.addf("rssi_dbm: %d\n", gNet->rssi());
  out.addf("reconnects: %lu\n", static_cast<unsigned long>(gNet->reconnects()));
  out.addf("reconnect_retries: %lu\n", static_cast<unsigned long>(gNet->retries()));
  out.addf("heap_free: %lu\n", static_cast<unsigned long>(ESP.getFreeHeap()));
  out.addf("heap_min_free: %lu\n", static_cast<unsigned long>(ESP.getMinFreeHeap()));
  out.addf("uptime_s: %lu\n", static_cast<unsigned long>(millis() / 1000u));
  if (lab::clock::valid()) {
    out.addf("clock: valid %s (local)\n", lab::clock::formatLocal(true).c_str());
  } else {
    out.add("clock: not set\n");
  }
  out.addf("rtc: %s%s\n", lab::clock::rtcPresent() ? "present" : "missing",
           session.clockWrittenToRtc ? ", set from network this session" : "");
  out.addf("speaker: %s\n", session.speakerOk ? "ok" : "unavailable");
  out.addf("log: %s\n", log::statusText());
  out.addf("key: %s\n", session.accessKey[0] != '\0' ? "required" : "none");
  out.addf("tiny_font_table: %s\n", session.tinySetOk ? "ok" : "MISMATCH (see PagerText.cpp inTinySet)");
  gServer->send(200, kTextPlain, out.c_str());
}

void handleRoot() {
  if (!admit()) {
    return;
  }
  TextBuf page(gReply, sizeof(gReply));
  page.add("<!doctype html><meta charset=utf-8>"
           "<meta name=viewport content='width=device-width,initial-scale=1'>"
           "<title>Pager</title><h3>Pager</h3>"
           "<form method=post action=/say>"
           "<input name=msg maxlength=500 size=40 autofocus placeholder=Message> "
           "<select name=p><option>normal<option>quiet<option>urgent</select> ");
  if (gSession->accessKey[0] != '\0') {
    // The key is limited to A-Z a-z 0-9 . _ - when it is loaded, so it needs no escaping.
    page.addf("<input type=hidden name=k value=%s>", gSession->accessKey);
  }
  page.add("<button>Send</button></form>");
  gServer->send(200, "text/html", page.c_str());
}

void handleNotFound() {
  if (!admit()) {
    return;
  }
  sendText(404, kEndpoints);
}

}  // namespace

void registerRoutes(WebServer &server, PagerSession &session, PagerNet &net) {
  gServer = &server;
  gSession = &session;
  gNet = &net;

  static const char *kCollectedHeaders[] = {"Content-Type"};
  server.collectHeaders(kCollectedHeaders, 1);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/say", HTTP_ANY, handleSay);
  server.on("/meter", HTTP_ANY, handleMeter);
  server.on("/ask", HTTP_ANY, handleAsk);
  server.on("/answer", HTTP_GET, handleAnswer);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/debug", HTTP_GET, handleDebug);
  server.onNotFound(handleNotFound);
}

}  // namespace lab::pager::api
