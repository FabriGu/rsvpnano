#include "lab/pager/PagerScreens.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "lab/core/LabFormat.h"
#include "lab/hal/WallClock.h"
#include "lab/pager/PagerLog.h"
#include "lab/pager/core/Elapsed.h"
#include "lab/pager/core/PagerStrings.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/WordPacer.h"
#include "lab/ui/LabUi.h"

namespace lab::pager::screens {

namespace {

using namespace lab::ui;
namespace str = lab::pager::strings;

constexpr int kGapPx = 12;             // between neighbouring fields on one row
constexpr int kRowInsetPx = 6;         // a meter row's text inside its band
// Lanes and the ask halves end 4 px above the footer rule.
constexpr int kBodyContentBottom = kBodyBottom - 4;  // 142
// The hero lane: text inset one margin inside its box.
constexpr int kHeroTextX = 2 * kMarginX;                // 24
constexpr int kHeroTextRight = kRightX - kMarginX;      // 616
constexpr int kHeroLabelY = kBodyRowY0 + 10;            // 40
constexpr int kHeroStatusY = kBodyRowY0 + 50;           // 80
constexpr int kHeroNoteY = kBodyRowY0 + 4 * kRowPitch;  // 118, the last body row
constexpr int kLinkDotPx = 10;
constexpr int kBodyH = kBodyBottom - kBodyTop;
constexpr int kGlyphH = kTinyGlyphH;
static_assert(kTinyGlyphHeight == kTinyGlyphH && kTinyGlyphAdvance == 6, "core tuning matches the tiny font");
static_assert(kFooterRotateMs == kDegradedRotateMs, "one degraded rotation period");
constexpr uint8_t kSerifPercents[] = {100, 60, 48};  // card and ask options
constexpr uint8_t kExampleSerifPercent = 38;  // the first-run curl line
constexpr int kReplayTrackY = 161;     // progress track y 161..166
constexpr int kReplayTrackH = 5;
constexpr int kReplayBodyBottom = 158;
constexpr size_t kFooterWords = 6;
// The first-run example. Serif: the tiny font has no '='.
constexpr char kCurlExample[] = "curl rsvp-bar.local/say -d msg=hi";

// The four colours one screen uses. An inverted urgent card swaps them.
struct Ink {
  uint16_t bg;
  uint16_t ink;
  uint16_t dim;
  uint16_t accent;
};

Ink themeInk(DisplayManager &d) {
  return {d.themeBackground(), d.themeWord(), d.themeDim(), d.themeFocus()};
}

int tinyW(DisplayManager &d, const String &s, int scale = kScaleBody) {
  return s.isEmpty() ? 0 : d.canvasTinyTextWidth(s, scale);
}

// --- Chrome ----------------------------------------------------------------

// The corner every screen shares, so silence can be trusted: a dot toggling
// once a second while reachable, "OFFLINE" when not; "DND" before it while the
// list's do-not-disturb is on. Returns the x where it starts.
int drawLink(DisplayManager &d, const Ink &c, const PagerSession &session, const PagerNet &net,
             uint32_t nowMs) {
  int x = kRightX;
  if (net.online()) {
    const bool beat = ((nowMs / kSlowRedrawMs) & 1u) == 0;
    x -= kLinkDotPx;
    d.canvasFillRect(x, kHeaderTextY + (kGlyphH * kScaleBody - kLinkDotPx) / 2, kLinkDotPx,
                     kLinkDotPx, beat ? c.ink : c.dim);
  } else {
    textRight(d, str::kOffline, x, kHeaderTextY, c.accent);
    x -= tinyW(d, str::kOffline);
  }
  if (session.presenter.manualDnd()) {
    x -= kGapPx;
    textRight(d, str::kDnd, x, kHeaderTextY, c.ink);
    x -= tinyW(d, str::kDnd);
  }
  return x;
}

// Header band: left text, then (optionally) extra right-hand text before the link.
void drawHeader(DisplayManager &d, const Ink &c, const String &left, uint16_t leftColor,
                const PagerSession &session, const PagerNet &net, uint32_t nowMs,
                const String &extra = String(), uint16_t extraColor = 0) {
  d.canvasFillRect(0, 0, kScreenW, kHeaderBottom, c.bg);
  int right = drawLink(d, c, session, net, nowMs);
  if (!extra.isEmpty()) {
    right -= kGapPx;
    textRight(d, extra, right, kHeaderTextY, extraColor);
    right -= tinyW(d, extra);
  }
  text(d, left, kMarginX, kHeaderTextY, leftColor, kScaleBody, right - kGapPx - kMarginX);
}

// Footer band: left text and a dim right field (an age, "+2 WAITING").
void drawFooter(DisplayManager &d, const Ink &c, const String &left, uint16_t leftColor,
                const String &right, uint16_t rightColor) {
  d.canvasFillRect(0, kFooterTop, kScreenW, kScreenH - kFooterTop, c.bg);
  const int rightW = tinyW(d, d.canvasFitTinyText(right, kScreenW / 2 - kMarginX, kScaleBody));
  textRight(d, right, kRightX, kFooterTextY, rightColor);
  text(d, left, kMarginX, kFooterTextY, leftColor, kScaleBody,
       kRightX - kMarginX - (rightW > 0 ? rightW + kFieldGapPx : 0));
}

// A centred footer note in any colour (ui::footerNote is ink or accent only).
void footerCentered(DisplayManager &d, const String &note, uint16_t color) {
  d.canvasFillRect(0, kFooterTop, kScreenW, kScreenH - kFooterTop, d.themeBackground());
  textCentered(d, note, kFooterTextY, color);
}

String ageOf(const Message &message, uint32_t nowMs) {
  char age[20];
  formatMessageAge(message, nowMs, lab::clock::epochUtc(), age, sizeof(age));
  return String(age);
}

String firstWordsOf(const char *text) {
  char words[kFooterWords * (kMaxTokenChars + 1)];
  firstWords(text, kFooterWords, words, sizeof(words));
  return String(words);
}

String unreadLabel(size_t unread) {
  char out[16];
  std::snprintf(out, sizeof(out), str::kNewFormat, static_cast<unsigned>(unread));
  return String(out);
}

String addressLine(const PagerNet &net) {
  return String(str::kHostName) + "  " + net.ip();
}

// --- Large text --------------------------------------------------------------

// Centred in the body at one tiny scale: the biggest of minScale..17 that fits.
void heroTiny(DisplayManager &d, const String &s, uint16_t color, int minScale) {
  const int scale = std::max(minScale, tinyScaleToFit(s.length(), kLargeTextMaxWidthPx, kBodyH,
                                                      minScale, kTinyScaleMax));
  d.canvasTinyText(s, (kScreenW - tinyW(d, s, scale)) / 2,
                   kBodyTop + (kBodyH - kGlyphH * scale) / 2, color, scale);
}

// The first serif size of kSerifPercents at which every line fits w x h.
uint8_t serifFit(DisplayManager &d, const String *lines, int count, int w, int h) {
  for (uint8_t pct : kSerifPercents) {
    bool fits = d.canvasSerifLineHeight(pct) * count <= h;
    for (int i = 0; i < count && fits; ++i) {
      fits = d.canvasSerifTextWidth(lines[i], pct) <= w;
    }
    if (fits) {
      return pct;
    }
  }
  return kSerifPercents[sizeof(kSerifPercents) - 1];
}

// One or two lines centred in the box (x, y, w, h): tiny at `scale` when every
// character has a glyph, otherwise the reader serif on the same breaks.
void drawLines(DisplayManager &d, const String *lines, int count, int scale, int x, int y, int w,
               int h, uint16_t color, bool tiny) {
  if (tiny) {
    const int gap = scale;  // one glyph pixel between the lines
    const int blockH = count * kGlyphH * scale + (count - 1) * gap;
    for (int i = 0; i < count; ++i) {
      d.canvasTinyText(lines[i], x + (w - tinyW(d, lines[i], scale)) / 2,
                       y + (h - blockH) / 2 + i * (kGlyphH * scale + gap), color, scale);
    }
    return;
  }
  const uint8_t pct = serifFit(d, lines, count, w, h);
  const int lineH = d.canvasSerifLineHeight(pct);
  const int top = y + (h - count * lineH) / 2;
  for (int i = 0; i < count; ++i) {
    d.canvasSerifText(lines[i], x + (w - d.canvasSerifTextWidth(lines[i], pct)) / 2,
                      top + i * lineH, color, pct);
  }
}

// --- Idle ----------------------------------------------------------------------

// The footer rotation: the message footer, the address, then every degraded note.
struct FooterItem {
  String left;
  String right;
  uint16_t color = 0;
  bool centred = false;  // a note
  bool problem = false;  // accent, via ui::footerNote
};

size_t idleFooterItems(DisplayManager &d, const PagerSession &session, const PagerNet &net,
                       uint32_t nowMs, FooterItem *items, size_t cap) {
  size_t n = 0;
  auto add = [&](const FooterItem &item) {
    if (n < cap) {
      items[n++] = item;
    }
  };
  const Message *newest = session.queue.newest(0);
  if (newest != nullptr) {
    FooterItem item;
    item.left = session.queue.unreadCount() > 0 ? String(str::kTapToRead) : firstWordsOf(newest->text);
    item.right = ageOf(*newest, nowMs);
    item.color = d.themeDim();
    add(item);
  }
  if (!net.ip().isEmpty() && newest != nullptr) {  // with no history the body shows it
    FooterItem item;
    item.left = addressLine(net);
    item.color = d.themeDim();
    add(item);
  }
  auto note = [&](const char *text, bool problem) {
    FooterItem item;
    item.left = text;
    item.centred = true;
    item.problem = problem;
    item.color = problem ? d.themeFocus() : d.themeDim();
    add(item);
  };
  if (log::status() == log::Status::NoCard) {
    note(str::kNoteNoSdCard, true);
  } else if (log::status() == log::Status::WriteFailed) {
    note(str::kNoteStorageError, true);
  }
  if (!session.speakerOk) {
    note(str::kNoteNoSpeaker, true);
  }
  if (!session.imuOk) {
    note(str::kNoteNoMotion, true);
  }
  if (net.online() && !net.mdnsUp()) {
    note(str::kNoteNoNameLookup, true);
  }
  if (session.accessKey[0] != '\0') {
    note(str::kNoteKeyRequired, false);
  }
  if (session.imuOk && !session.flip.calibrated()) {
    note(str::kNoteLearnFlat, false);
  }
  if (!lab::clock::valid()) {
    note(str::kNoteClockNotSet, false);
  }
  return n;
}

void idle(DisplayManager &d, const PagerSession &session, const PagerNet &net, uint32_t nowMs) {
  const Ink c = themeInk(d);
  d.canvasClear();
  String left = str::kTitle;
  const bool clockOk = lab::clock::valid();
  if (clockOk) {
    left += "  ";
    left += lab::clock::formatLocal(false);
  }
  drawHeader(d, c, left, c.dim, session, net, nowMs);

  const size_t unread = session.queue.unreadCount();
  if (session.queue.count() == 0) {
    // First run: how to send the first message.
    if (net.online()) {
      textCentered(d, addressLine(net), kNoticeHeadY, c.ink, kScaleHeadline);
    } else {
      textCentered(d, str::kNoWifiRetrying, kNoticeHeadY, c.accent, kScaleHeadline);
    }
    const int lineH = d.canvasSerifLineHeight(kExampleSerifPercent);
    const int w = d.canvasSerifTextWidth(kCurlExample, kExampleSerifPercent);
    d.canvasSerifText(kCurlExample, (kScreenW - w) / 2,
                      kNoticeDetailY + kGlyphH * kScaleBody / 2 - lineH / 2, c.dim,
                      kExampleSerifPercent);
    textCentered(d, str::kSwipeForOptions, kNoticeActionY, c.dim);
  } else if (unread > 0) {
    heroTiny(d, unreadLabel(unread), c.ink, 5);
  } else if (clockOk) {
    const String local = lab::clock::formatLocal(true);  // "2026-12-21 14:05"
    heroTiny(d, local.substring(local.length() - 5), c.ink, 5);
  } else {
    textCentered(d, str::kNothingNew, kBodyTop + (kBodyH - kGlyphH * kScaleDisplay) / 2, c.dim,
                 kScaleDisplay);
  }

  if (session.problemNote != nullptr &&
      elapsedMs(nowMs, session.problemNoteSinceMs) < lab::ui::kProblemNoteMs) {
    footerNote(d, session.problemNote, true);
    return;
  }
  FooterItem items[10];
  const size_t count = idleFooterItems(d, session, net, nowMs, items, 10);
  if (count == 0) {
    return;
  }
  const FooterItem &item = items[(nowMs / kFooterRotateMs) % count];
  if (item.centred && item.problem) {
    footerNote(d, item.left, true);
  } else if (item.centred) {
    footerCentered(d, item.left, item.color);
  } else {
    drawFooter(d, c, item.left, item.color, item.right, c.dim);
  }
}

// --- Card ----------------------------------------------------------------------

void card(DisplayManager &d, const PagerSession &session, const PagerNet &net,
          const Message &message, uint32_t nowMs) {
  const Presenter &presenter = session.presenter;
  const CardLayout layout = cardLayout(message.text);
  String lines[2] = {String(message.text).substring(0, layout.line1Len),
                     String(message.text).substring(layout.line2Start,
                                                    layout.line2Start + layout.line2Len)};
  const int lineCount = layout.line2Len > 0 ? 2 : 1;
  const bool tiny = allInTinySet(message.text);

  const bool urgent = presenter.cardUrgent();
  const bool pulseOn = presenter.cardUrgentPulsing(nowMs) && ((nowMs / kUrgentPulseMs) & 1u) == 0;
  // Serif glyphs are anti-aliased against the theme background, so a serif
  // card cannot be inverted: its header and footer bands are, instead.
  Ink chrome = themeInk(d);
  uint16_t bodyBg = chrome.bg;
  uint16_t headline = urgent ? chrome.accent : chrome.ink;
  if (pulseOn) {
    const Ink inverted = {chrome.accent, chrome.bg, chrome.bg, chrome.bg};
    if (tiny) {
      bodyBg = chrome.accent;
      headline = chrome.bg;
    }
    chrome = inverted;
  }
  d.canvasFillRect(0, kBodyTop, kScreenW, kBodyH, bodyBg);

  String title = message.title[0] != '\0' ? String(message.title)
                                          : String(urgent ? str::kUrgent : str::kMessage);
  drawHeader(d, chrome, title, urgent ? chrome.accent : chrome.dim, session, net, nowMs);
  drawLines(d, lines, lineCount, layout.scale, kMarginX, kBodyTop, kLargeTextMaxWidthPx, kBodyH,
            headline, tiny);

  char hint[48];
  const size_t words = countWords(message.text);
  if (message.unread && !layout.whole) {
    std::snprintf(hint, sizeof(hint), str::kMoreWordsFormat,
                  static_cast<unsigned>(words > layout.wordsShown ? words - layout.wordsShown : 0));
  } else {
    std::snprintf(hint, sizeof(hint), "%s", message.unread ? str::kTapToClear : str::kTapToClose);
  }
  String right;
  const size_t waiting = session.queue.pendingCount();
  if (waiting > 0) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), str::kWaitingFormat, static_cast<unsigned>(waiting));
    right = buf;
  } else {
    right = ageOf(message, nowMs);
  }
  drawFooter(d, chrome, hint, chrome.dim, right, chrome.dim);
}

// --- Replay --------------------------------------------------------------------

// One font and one size per replayed message, chosen when its replay starts
// (the first frame of a message not seen before) and kept for every word, so
// the ORP letter never moves.
struct ReplayFit {
  uint16_t id = 0;
  uint32_t textHash = 0;
  bool tiny = false;
  int scale = kReplayScaleMin;          // tiny font
  uint8_t serifPercent = 100;           // reader serif
};

uint32_t hashText(const char *text) {
  uint32_t hash = 2166136261u;
  for (const char *p = text; *p != '\0'; ++p) {
    hash = (hash ^ static_cast<uint8_t>(*p)) * 16777619u;
  }
  return hash;
}

// The largest of kSerifPercents at which every word, its ORP letter's left
// edge at kReplayAnchorX, stays inside kReplayLeftPx..kReplayRightPx; the
// smallest when none does (the word is then shifted inside the margins).
uint8_t replaySerifPercent(DisplayManager &d, const char *text) {
  const size_t words = countWords(text);
  char word[kWordBufferSize];
  for (uint8_t pct : kSerifPercents) {
    bool fits = d.canvasSerifLineHeight(pct) <= kReplayBodyBottom;
    for (size_t i = 0; i < words && fits; ++i) {
      wordAt(text, i, word, sizeof(word));
      const String all(word);
      const int left = kReplayAnchorX - d.canvasSerifTextWidth(all.substring(0, orpIndex(word)), pct);
      fits = left >= kReplayLeftPx && left + d.canvasSerifTextWidth(all, pct) <= kReplayRightPx;
    }
    if (fits) {
      return pct;
    }
  }
  return kSerifPercents[sizeof(kSerifPercents) - 1];
}

const ReplayFit &replayFit(DisplayManager &d, const Message &message) {
  static ReplayFit fit;
  const uint32_t hash = hashText(message.text);
  if (fit.id != message.id || fit.textHash != hash) {
    fit.id = message.id;
    fit.textHash = hash;
    fit.tiny = allInTinySet(message.text);
    if (fit.tiny) {
      fit.scale = replayTinyScale(message.text);
    } else {
      fit.serifPercent = replaySerifPercent(d, message.text);
    }
  }
  return fit;
}

void replay(DisplayManager &d, const PagerSession &session, uint32_t nowMs) {
  const Ink c = themeInk(d);
  const Presenter &presenter = session.presenter;
  d.canvasClear();
  const Message *message = presenter.card();
  const size_t index = presenter.replayIndex(nowMs);
  char word[kWordBufferSize] = "";
  if (message != nullptr) {
    wordAt(message->text, index, word, sizeof(word));
  }
  const size_t orp = orpIndex(word);
  const String all(word);
  const String prefix = all.substring(0, orp);
  const String focus = all.substring(orp, orp + 1);
  const String suffix = all.substring(orp + 1);
  const ReplayFit *fit = message != nullptr ? &replayFit(d, *message) : nullptr;
  if (fit != nullptr && fit->tiny) {
    const int scale = fit->scale;
    const int x = replayWordX(word, scale);
    const int y = (kReplayBodyBottom - kGlyphH * scale) / 2;
    const int advance = kTinyGlyphAdvance * scale;
    d.canvasTinyText(prefix, x, y, c.ink, scale);
    d.canvasTinyText(focus, x + static_cast<int>(prefix.length()) * advance, y, c.accent, scale);
    d.canvasTinyText(suffix, x + static_cast<int>(prefix.length() + focus.length()) * advance, y,
                     c.ink, scale);
  } else if (fit != nullptr && !all.isEmpty()) {
    const uint8_t pct = fit->serifPercent;
    const int prefixW = d.canvasSerifTextWidth(prefix, pct);
    const int focusW = d.canvasSerifTextWidth(focus, pct);
    const int totalW = d.canvasSerifTextWidth(all, pct);
    int x = kReplayAnchorX - prefixW;
    x = std::max(kReplayLeftPx, std::min(x, kReplayRightPx - totalW));
    const int y = (kReplayBodyBottom - d.canvasSerifLineHeight(pct)) / 2;
    d.canvasSerifText(prefix, x, y, c.ink, pct);
    d.canvasSerifText(focus, x + prefixW, y, c.accent, pct);
    d.canvasSerifText(suffix, x + prefixW + focusW, y, c.ink, pct);
  }
  // A thin progress track, so the length of the message is never a surprise.
  const int trackW = kRightX - kMarginX;
  d.canvasFillRect(kMarginX, kReplayTrackY + kReplayTrackH / 2, trackW, 1, c.dim);
  const size_t total = presenter.replayWordCount();
  if (total > 0) {
    const int done = static_cast<int>(static_cast<uint32_t>(trackW) * (index + 1) / total);
    d.canvasFillRect(kMarginX, kReplayTrackY, std::min(done, trackW), kReplayTrackH, c.ink);
  }
}

// --- Meters ----------------------------------------------------------------------

struct LaneInk {
  uint16_t text;
  uint16_t fill;
  int fillFrom = 0;  // px inside the box
  int fillW = 0;
};

// What a lane's bar shows inside a box innerW px wide.
LaneInk laneInk(DisplayManager &d, const Lane &lane, uint32_t nowMs, int innerW) {
  const Ink c = themeInk(d);
  LaneInk out{c.ink, c.bg};
  if (lane.state == LaneState::Done) {
    out = {c.bg, c.ink, 0, innerW};  // solid, text in the background colour
    return out;
  }
  if (lane.state == LaneState::Failed) {
    out = {c.accent, c.bg, 0, 0};
    return out;
  }
  const int pct = MeterBoard::percent(lane);
  const int proportional = pct >= 0 ? innerW * pct / 100 : innerW;
  if (MeterBoard::isStale(lane, nowMs)) {
    out = {c.dim, d.blend(c.dim, kAlphaMid), 0, proportional};
    return out;
  }
  if (lane.state == LaneState::Waiting) {
    const bool pulsing = elapsedMs(nowMs, lane.stateSinceMs) < kMeterPulseForMs;
    const bool on = !pulsing || ((nowMs / kMeterPulseMs) & 1u) == 0;
    out = {c.accent, d.blend(c.accent, kAlphaFaint), 0, on ? proportional : 0};
    return out;
  }
  if (lane.determinate) {
    out = {c.ink, d.blend(c.ink, kAlphaFaint), 0, proportional};
    return out;
  }
  // Running with no maximum: an 80 px segment sweeping 40 px per redraw.
  constexpr int kSweepW = 80;
  constexpr int kSweepStep = 40;
  const int span = innerW + kSweepW;
  const int head = static_cast<int>((nowMs / kMeterRedrawMs) * kSweepStep % span) - kSweepW;
  const int from = std::max(0, head);
  const int to = std::min(innerW, head + kSweepW);
  out = {c.ink, d.blend(c.ink, kAlphaMid), from, std::max(0, to - from)};
  return out;
}

void fillLane(DisplayManager &d, const LaneInk &lane, int x, int y, int h) {
  if (lane.fillW > 0) {
    d.canvasFillRect(x + lane.fillFrom, y, lane.fillW, h, lane.fill);
  }
}

void heroLane(DisplayManager &d, const Lane &lane, uint32_t nowMs) {
  const Ink c = themeInk(d);
  constexpr int kBoxY = bodyRowY(0);  // 30
  constexpr int kBoxH = kBodyContentBottom - kBoxY;
  constexpr int kInset = 2;
  const int boxW = kRightX - kMarginX;
  outlineRect(d, kMarginX, kBoxY, boxW, kBoxH, kInset, c.dim);
  const LaneInk ink = laneInk(d, lane, nowMs, boxW - 2 * kInset);
  fillLane(d, ink, kMarginX + kInset, kBoxY + kInset, kBoxH - 2 * kInset);
  char status[48];
  MeterBoard::formatStatus(lane, nowMs, status, sizeof(status));
  text(d, lane.label, kHeroTextX, kHeroLabelY, ink.text, kScaleHeadline, kHeroTextRight - kHeroTextX);
  textRight(d, status, kHeroTextRight, kHeroStatusY, ink.text, kScaleDisplay);
  text(d, lane.note, kHeroTextX, kHeroNoteY, lane.state == LaneState::Done ? ink.text : c.dim,
       kScaleBody, kHeroTextRight - kHeroTextX);
}

void rowLane(DisplayManager &d, const Lane &lane, int row, uint32_t nowMs) {
  const Ink c = themeInk(d);
  const int y = bodyRowY(row);
  const int bandY = y - 3;
  constexpr int kBandH = 20;
  const int bandW = kRightX - kMarginX;
  const LaneInk ink = laneInk(d, lane, nowMs, bandW);
  fillLane(d, ink, kMarginX, bandY, kBandH);
  if (lane.state == LaneState::Failed) {
    outlineRect(d, kMarginX, bandY, bandW, kBandH, 1, c.dim);
  }
  char status[48];
  MeterBoard::formatStatus(lane, nowMs, status, sizeof(status));
  const int statusRight = kRightX - kRowInsetPx;
  textRight(d, status, statusRight, y, ink.text);
  String left = lane.label;
  if (lane.note[0] != '\0') {
    left += "  ";
    left += lane.note;
  }
  text(d, left, kMarginX + kRowInsetPx, y, ink.text, kScaleBody,
       statusRight - tinyW(d, status) - kGapPx - (kMarginX + kRowInsetPx));
}

void meters(DisplayManager &d, const PagerSession &session, const PagerNet &net, uint32_t nowMs) {
  const Ink c = themeInk(d);
  const MeterBoard &board = session.meters;
  d.canvasClear();
  const size_t unread = session.queue.unreadCount();
  drawHeader(d, c, str::kTitle, c.dim, session, net, nowMs, unread > 0 ? unreadLabel(unread) : "",
             c.ink);
  bool finishedOrStale = false;
  const size_t count = std::min(board.count(), kMaxMeters);
  for (size_t i = 0; i < kMaxMeters; ++i) {
    const Lane *lane = board.displayLane(i);
    if (lane == nullptr) {
      break;
    }
    finishedOrStale = finishedOrStale || lane->finished() || MeterBoard::isStale(*lane, nowMs);
    if (count == 1) {
      heroLane(d, *lane, nowMs);
    } else {
      rowLane(d, *lane, static_cast<int>(i), nowMs);
    }
  }
  const Message *newest = session.queue.newest(0);
  if (finishedOrStale) {
    drawFooter(d, c, str::kTapToClearFinished, c.dim, newest ? ageOf(*newest, nowMs) : "", c.dim);
  } else if (newest != nullptr) {
    drawFooter(d, c, firstWordsOf(newest->text), c.dim, ageOf(*newest, nowMs), c.dim);
  }
}

// --- Ask -------------------------------------------------------------------------

void ask(DisplayManager &d, const PagerSession &session, const PagerNet &net, uint32_t nowMs) {
  const Ink c = themeInk(d);
  const AskState &state = session.ask;
  const Presenter &presenter = session.presenter;
  const bool expired = presenter.expiredShowing();
  const int flashSide = presenter.askFlashSide();
  d.canvasClear();

  // Header: the question, and the countdown while it can still be answered.
  String countdown;
  if (state.pending()) {
    char buf[12];
    core::formatCountdown(state.remainingSeconds(nowMs), buf, sizeof(buf));
    countdown = buf;
  }
  const int questionW = kRightX - (countdown.isEmpty() ? 0 : tinyW(d, countdown) + kFieldGapPx) - kMarginX;
  const size_t perLine = static_cast<size_t>(questionW / (kTinyGlyphAdvance * kScaleBody));
  const char *question = state.question();
  const size_t length = std::strlen(question);
  textRight(d, countdown, kRightX, kHeaderTextY, c.dim);
  int halvesTop = bodyRowY(0);
  if (length <= perLine) {
    text(d, question, kMarginX, kHeaderTextY, c.ink, kScaleBody, questionW);
  } else {
    // Too long for the header: it continues on the first body row.
    const size_t first = twoLineBreak(question, perLine);
    const char *rest = question + first;
    while (*rest == ' ') {
      ++rest;
    }
    text(d, String(question).substring(0, first), kMarginX, kHeaderTextY, c.ink, kScaleBody,
         questionW);
    text(d, rest, kMarginX, bodyRowY(0), c.ink);
    halvesTop = bodyRowY(1);
  }
  constexpr int kHalvesBottom = kBodyContentBottom;
  const int halvesH = kHalvesBottom - halvesTop;

  // While a tilt is held, its half fills from the outer edge toward the divider.
  const int tiltSide = state.pending() && state.tiltArmed() ? state.tiltSide() : -1;
  if (tiltSide >= 0) {
    const int fillW = static_cast<int>(state.tiltProgress(nowMs) * static_cast<float>(kAskSplitX - 1));
    const int x = tiltSide == 0 ? 0 : kScreenW - fillW;
    d.canvasFillRect(x, halvesTop, fillW, halvesH, d.blend(c.ink, kAlphaMid));
  }
  const bool blinkOn = ((nowMs / kAskBlinkMs) & 1u) == 0;
  for (int side = 0; side < 2; ++side) {
    const int left = side == 0 ? 0 : kAskSplitX + 1;
    const int width = side == 0 ? kAskSplitX - 1 : kScreenW - left;
    const char *option = state.option(side);
    const bool tiny = allInTinySet(option);
    uint16_t color = c.ink;
    if (expired) {
      color = d.blend(c.dim, kAlphaMid);
    } else if (flashSide >= 0 && flashSide != side) {
      color = c.dim;
    } else if (flashSide == side && blinkOn) {
      if (tiny) {
        d.canvasFillRect(left, halvesTop, width, halvesH, c.ink);
        color = c.bg;
      } else {
        outlineRect(d, left + 2, halvesTop, width - 4, halvesH, 2, c.ink);
      }
    }
    const String line(option);
    const int boxW = width - 2 * kGapPx;
    const int scale = std::max(kScaleBody, tinyScaleToFit(line.length(), boxW, halvesH, kScaleBody,
                                                          kTinyScaleMax));
    drawLines(d, &line, 1, scale, left + kGapPx, halvesTop, boxW, halvesH, color, tiny);
  }
  d.canvasFillRect(kAskSplitX - 1, halvesTop, 2, halvesH, c.dim);

  if (expired) {
    footerCentered(d, str::kExpired, c.dim);
  } else if (flashSide >= 0) {
    footerNote(d, str::kAnswerSent, false);
  } else if (!session.imuOk || !state.tiltAnswers()) {
    footerCentered(d, str::kAskTapOnly, c.dim);
  } else if (!state.tiltArmed()) {
    footerCentered(d, str::kLevelToTilt, c.dim);
  } else {
    footerCentered(d, str::kAskHint, c.dim);
  }
}

}  // namespace

void draw(DisplayManager &display, const PagerSession &session, const PagerNet &net,
          uint32_t nowMs) {
  const Presenter &presenter = session.presenter;
  switch (presenter.view()) {
    case View::Dark:
      dark(display);
      return;
    case View::Ask:
      ask(display, session, net, nowMs);
      return;
    case View::Replay:
      replay(display, session, nowMs);
      return;
    case View::Card:
      if (const Message *message = presenter.card()) {
        card(display, session, net, *message, nowMs);
        return;
      }
      break;  // folded on the next tick; the idle screen meanwhile
    case View::Meters:
      meters(display, session, net, nowMs);
      return;
    case View::Idle:
    default:
      break;
  }
  idle(display, session, net, nowMs);
}

void connecting(DisplayManager &display, const char *ssid, int dots) {
  String detail(ssid);
  for (int i = 0; i < dots; ++i) {
    detail += '.';
  }
  notice(display, strings::kConnecting, detail, "", false);
}

void dark(DisplayManager &display) {
  display.canvasFillRect(0, 0, display.canvasWidth(), display.canvasHeight(), 0x0000);
}

}  // namespace lab::pager::screens
