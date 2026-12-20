#include "lab/pager/PagerScreens.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/PagerTuning.h"
#include "lab/pager/core/WordPacer.h"

namespace lab::pager::screens {

namespace {

constexpr int kMargin = 10;
constexpr int kSmallScale = 2;                             // the UI's usual text: 14 px tall
constexpr int kSmallHeight = kTinyGlyphHeight * kSmallScale;
constexpr int kTopRowY = 4;
// Between the top row and the footer there is room for the tiny font at its
// largest scale (18 x 7 = 126 px).
constexpr int kBodyTop = 22;
constexpr int kBodyHeight = 128;
constexpr int kFooterY = 154;
constexpr int kBeatDotSize = 10;
constexpr uint8_t kSerifMinPercent = 12;
constexpr uint8_t kExampleSerifPercent = 34;               // about 21 px tall
constexpr int kOutline = 2;

int textWidth(DisplayManager &display, const char *text, int scale) {
  return display.canvasTinyTextWidth(text, scale);
}

void textLeft(DisplayManager &display, const char *text, int x, int y, uint16_t color,
              int scale = kSmallScale) {
  display.canvasTinyText(text, x, y, color, scale);
}

void textRight(DisplayManager &display, const char *text, int rightX, int y, uint16_t color,
               int scale = kSmallScale) {
  display.canvasTinyText(text, rightX - textWidth(display, text, scale), y, color, scale);
}

void textCentered(DisplayManager &display, const char *text, int centerX, int y, uint16_t color,
                  int scale) {
  display.canvasTinyText(text, centerX - textWidth(display, text, scale) / 2, y, color, scale);
}

// The large-text rule: tiny font at the largest scale from 18 down to 4 that
// fits when every character has a 5x7 glyph, otherwise the reader's serif at
// 100% (shrunk only as far as needed to fit the box).
void drawLarge(DisplayManager &display, const char *text, int left, int width, int top, int height,
               uint16_t color, int maxWidth) {
  const size_t length = std::strlen(text);
  if (length == 0) {
    return;
  }
  maxWidth = std::min(maxWidth, width);
  if (allInTinySet(text)) {
    int scale = tinyScaleToFit(length, maxWidth, height);
    if (scale == 0) {
      // Too long even at the smallest "large" scale: keep shrinking so it is
      // at least all on screen.
      scale = kTinyScaleMin - 1;
      while (scale > 1 && tinyTextWidth(length, scale) > maxWidth) {
        --scale;
      }
    }
    const int textW = tinyTextWidth(length, scale);
    display.canvasTinyText(text, left + (width - textW) / 2,
                           top + (height - kTinyGlyphHeight * scale) / 2, color, scale);
    return;
  }

  const String serif(text);
  int percent = 100;
  const int fullHeight = display.canvasSerifLineHeight(100);
  if (fullHeight > height && fullHeight > 0) {
    percent = std::max<int>(kSerifMinPercent, 100 * height / fullHeight);
  }
  int textW = display.canvasSerifTextWidth(serif, static_cast<uint8_t>(percent));
  if (textW > maxWidth && textW > 0) {
    percent = std::max<int>(kSerifMinPercent, percent * maxWidth / textW);
    textW = display.canvasSerifTextWidth(serif, static_cast<uint8_t>(percent));
    while (textW > maxWidth && percent > kSerifMinPercent) {
      --percent;
      textW = display.canvasSerifTextWidth(serif, static_cast<uint8_t>(percent));
    }
  }
  const int lineHeight = display.canvasSerifLineHeight(static_cast<uint8_t>(percent));
  display.canvasSerifText(serif, left + (width - textW) / 2, top + (height - lineHeight) / 2, color,
                          static_cast<uint8_t>(percent));
}

// The link corner, right-aligned at `rightX`. Returns the x where it starts,
// so a caller can keep its own text clear of it.
int drawLink(DisplayManager &display, const Link &link, int rightX, int y, uint16_t strong,
             uint16_t weak, uint16_t alarm) {
  int x = rightX;
  if (!link.online) {
    textRight(display, "OFFLINE", x, y, alarm);
    x -= textWidth(display, "OFFLINE", kSmallScale);
  } else {
    x -= kBeatDotSize;
    display.canvasFillRect(x, y + (kSmallHeight - kBeatDotSize) / 2, kBeatDotSize, kBeatDotSize,
                           link.beat ? strong : weak);
  }
  if (link.dnd) {
    x -= 12;
    textRight(display, "DND", x, y, alarm);
    x -= textWidth(display, "DND", kSmallScale);
  }
  return x - 12;
}

void outlineRect(DisplayManager &display, int x, int y, int width, int height, uint16_t color) {
  display.canvasFillRect(x, y, width, kOutline, color);
  display.canvasFillRect(x, y + height - kOutline, width, kOutline, color);
  display.canvasFillRect(x, y, kOutline, height, color);
  display.canvasFillRect(x + width - kOutline, y, kOutline, height, color);
}

void drawLane(DisplayManager &display, const Lane &lane, uint32_t nowMs, int top, int barHeight,
              int maxScale, int noteY, int noteRightX) {
  const int width = display.canvasWidth();
  const int barX = kMargin;
  const int barW = width - 2 * kMargin;
  const bool stale = MeterBoard::isStale(lane, nowMs);
  const uint16_t ink = stale ? display.themeDim() : display.themeWord();
  const bool pulseHigh = ((nowMs / kMeterPulseMs) & 1u) == 0;

  // Fill: how far along, or for a lane with no maximum, what state it is in.
  const int inner = barW - 2 * kOutline;
  int fillW = 0;
  uint16_t fill = display.blend(display.themeWord(), 96);
  if (lane.state == LaneState::Failed) {
    fillW = inner;
    fill = display.blend(display.themeFocus(), 150);
  } else if (lane.state == LaneState::Done) {
    fillW = inner;
    fill = display.blend(display.themeWord(), 130);
  } else if (lane.determinate) {
    fillW = inner * MeterBoard::percent(lane) / 100;
    if (lane.state == LaneState::Waiting) {
      fill = display.blend(display.themeWord(), pulseHigh ? 110 : 50);
    }
  } else {
    fillW = inner;
    fill = display.blend(display.themeWord(),
                         lane.state == LaneState::Waiting ? (pulseHigh ? 110 : 30) : 50);
  }
  if (stale) {
    fill = display.blend(display.themeDim(), 60);  // greyed
  }
  outlineRect(display, barX, top, barW, barHeight, ink);
  if (fillW > 0) {
    display.canvasFillRect(barX + kOutline, top + kOutline, fillW, barHeight - 2 * kOutline, fill);
  }

  // Label left, status right, at the largest scale at which both fit.
  char status[48];
  MeterBoard::formatStatus(lane, nowMs, status, sizeof(status));
  const int room = barW - 4 * kMargin;
  int scale = maxScale;
  while (scale > kSmallScale &&
         (textWidth(display, lane.label, scale) + textWidth(display, status, scale) + 2 * kMargin > room ||
          kTinyGlyphHeight * scale > barHeight - 3 * kOutline)) {
    --scale;
  }
  const int textY = top + (barHeight - kTinyGlyphHeight * scale) / 2;
  textLeft(display, lane.label, barX + 2 * kMargin, textY, ink, scale);
  textRight(display, status, barX + barW - 2 * kMargin, textY, ink, scale);

  if (lane.note[0] != '\0') {
    // Keep the note clear of the link corner on the last lane.
    char note[kMaxNoteChars + 1];
    copyText(note, sizeof(note), lane.note);
    size_t length = std::strlen(note);
    while (length > 0 && barX + textWidth(display, note, kSmallScale) > noteRightX) {
      note[--length] = '\0';
    }
    textLeft(display, note, barX, noteY, display.themeDim());
  }
}

}  // namespace

void notice(DisplayManager &display, const char *line1, const char *line2) {
  display.canvasClear();
  display.canvasTinyTextCentered(line1, 58, display.themeWord(), 3);
  if (line2 != nullptr && line2[0] != '\0') {
    display.canvasTinyTextCentered(line2, 100, display.themeDim(), kSmallScale);
  }
  display.canvasFlush();
}

void idle(DisplayManager &display, const IdleModel &model) {
  const int width = display.canvasWidth();
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  const uint16_t focus = display.themeFocus();
  char line[96];

  display.canvasClear();
  textLeft(display, "PAGER", kMargin, 6, word, 3);
  drawLink(display, model.link, width - kMargin, 8, word, dim, focus);

  // The address is always shown: mDNS does not work on every network.
  if (model.ip[0] != '\0') {
    std::snprintf(line, sizeof(line), "%s.LOCAL   %s", model.hostName, model.ip);
    textLeft(display, line, kMargin, 36, word);
  } else {
    std::snprintf(line, sizeof(line), "%s.LOCAL   WAITING FOR WI-FI", model.hostName);
    textLeft(display, line, kMargin, 36, focus);
  }

  // The example is drawn with the reader font: the tiny font has no lower
  // case and no '=', and curl's options are case sensitive.
  std::snprintf(line, sizeof(line), "curl %s.local/say -d msg=hi", model.hostName);
  display.canvasSerifText(line, kMargin, 58, dim, kExampleSerifPercent);

  if (model.link.dnd) {
    std::snprintf(line, sizeof(line), "DO NOT DISTURB - %u WAITING - SWIPE FOR MENU",
                  static_cast<unsigned>(model.waiting));
    textLeft(display, line, kMargin, 92, focus);
  } else if (model.unread > 0) {
    std::snprintf(line, sizeof(line), "%u UNREAD - SWIPE UP OR DOWN FOR HISTORY",
                  static_cast<unsigned>(model.unread));
    textLeft(display, line, kMargin, 92, focus);
  } else {
    textLeft(display, "NOTHING NEW - SWIPE UP OR DOWN FOR HISTORY", kMargin, 92, dim);
  }

  if (model.lastLine[0] != '\0') {
    textLeft(display, model.lastLine, kMargin, 114, word);
  }
  if (model.note[0] != '\0') {
    textLeft(display, model.note, kMargin, kFooterY, model.noteIsProblem ? focus : dim);
  }
  display.canvasFlush();
}

void card(DisplayManager &display, const Message &message, const CardModel &model) {
  const int width = display.canvasWidth();
  const int height = display.canvasHeight();
  char headline[kHeadlineBufferSize];
  cardHeadline(message.text, headline, sizeof(headline));

  // Serif glyphs are anti-aliased against the theme background, so a serif
  // headline cannot sit on the focus colour: it gets inverted bands instead
  // of a fully inverted card.
  const bool fullInvert = model.inverted && allInTinySet(headline);
  const bool bands = model.inverted && !fullInvert;
  const uint16_t background = display.themeBackground();
  const uint16_t focus = display.themeFocus();

  display.canvasClear();
  uint16_t headlineInk = model.urgent ? focus : display.themeWord();
  uint16_t chromeInk = model.urgent ? focus : display.themeDim();
  uint16_t beatWeak = display.themeDim();
  if (fullInvert) {
    display.canvasFillRect(0, 0, width, height, focus);
    headlineInk = background;
    chromeInk = background;
    beatWeak = display.blend(focus, 120);
  } else if (bands) {
    display.canvasFillRect(0, 0, width, kBodyTop - 2, focus);
    display.canvasFillRect(0, kFooterY - 4, width, height - (kFooterY - 4), focus);
    chromeInk = background;
    beatWeak = display.blend(focus, 120);
  }

  const char *title = message.title[0] != '\0' ? message.title : (model.urgent ? "URGENT" : "MESSAGE");
  textLeft(display, title, kMargin, kTopRowY, chromeInk);
  drawLink(display, model.link, width - kMargin, kTopRowY, chromeInk, beatWeak, chromeInk);

  drawLarge(display, headline, 0, width, kBodyTop, kBodyHeight, headlineInk, kLargeTextMaxWidthPx);

  char hint[64];
  if (model.moreWords > 0) {
    std::snprintf(hint, sizeof(hint), "+%u WORDS - TAP OR PICK UP TO READ",
                  static_cast<unsigned>(model.moreWords));
  } else if (message.unread) {
    std::snprintf(hint, sizeof(hint), "TAP TO CLEAR");
  } else {
    std::snprintf(hint, sizeof(hint), "TAP TO CLOSE");
  }
  textLeft(display, hint, kMargin, kFooterY, chromeInk);

  // One or the other: both would run into the hint on the left.
  char right[24];
  if (model.waiting > 0) {
    std::snprintf(right, sizeof(right), "+%u WAITING", static_cast<unsigned>(model.waiting));
  } else {
    copyText(right, sizeof(right), model.age);
  }
  textRight(display, right, width - kMargin, kFooterY, chromeInk);
  display.canvasFlush();
}

void newCount(DisplayManager &display, size_t total, const char *hint, const Link &link) {
  const int width = display.canvasWidth();
  char big[16];
  std::snprintf(big, sizeof(big), "%u NEW", static_cast<unsigned>(total));
  display.canvasClear();
  drawLink(display, link, width - kMargin, kTopRowY, display.themeWord(), display.themeDim(),
           display.themeFocus());
  drawLarge(display, big, 0, width, kBodyTop, kBodyHeight, display.themeWord(), kLargeTextMaxWidthPx);
  if (hint != nullptr && hint[0] != '\0') {
    textCentered(display, hint, width / 2, kFooterY, display.themeDim(), kSmallScale);
  }
  display.canvasFlush();
}

void replayWord(DisplayManager &display, const char *word, size_t index, size_t wordCount) {
  const int width = display.canvasWidth();
  display.canvasClear();
  drawLarge(display, word, 0, width, 8, 144, display.themeWord(), kLargeTextMaxWidthPx);
  // A thin progress line, so the length of the message is never a surprise.
  const int trackW = width - 2 * kMargin;
  display.canvasFillRect(kMargin, 163, trackW, 1, display.themeDim());
  if (wordCount > 0) {
    const int done = static_cast<int>((static_cast<uint32_t>(trackW) * (index + 1)) / wordCount);
    display.canvasFillRect(kMargin, 161, std::min(done, trackW), 5, display.themeWord());
  }
  display.canvasFlush();
}

void meters(DisplayManager &display, const MeterBoard &board, uint32_t nowMs, const Link &link) {
  const int width = display.canvasWidth();
  const int height = display.canvasHeight();
  const size_t lanes = std::max<size_t>(1, std::min(board.count(), kMaxMeters));

  // One lane: a fat 120 px bar. Two or three: stacked.
  int laneHeight = height;
  int barOffset = 8;
  int barHeight = 120;
  int maxScale = 5;
  int noteOffset = 136;
  if (lanes == 2) {
    laneHeight = height / 2;
    barOffset = 4;
    barHeight = 58;
    maxScale = 4;
    noteOffset = 66;
  } else if (lanes >= 3) {
    laneHeight = height / 3;
    barOffset = 2;
    barHeight = 36;
    maxScale = 3;
    noteOffset = 41;
  }

  display.canvasClear();
  const int lastNoteY = static_cast<int>(lanes - 1) * laneHeight + noteOffset;
  const int linkLeft = drawLink(display, link, width - kMargin, lastNoteY, display.themeWord(),
                                display.themeDim(), display.themeFocus());
  for (size_t i = 0; i < lanes; ++i) {
    const Lane *lane = board.displayLane(i);
    if (lane == nullptr) {
      break;
    }
    const int top = static_cast<int>(i) * laneHeight;
    drawLane(display, *lane, nowMs, top + barOffset, barHeight, maxScale, top + noteOffset,
             i + 1 == lanes ? linkLeft : width - kMargin);
  }
  display.canvasFlush();
}

void ask(DisplayManager &display, const AskState &askState, uint32_t nowMs, int flashSide,
         bool flashOn) {
  const int width = display.canvasWidth();
  const uint16_t word = display.themeWord();
  const uint16_t dim = display.themeDim();
  const uint16_t background = display.themeBackground();
  constexpr int kQuestionHeight = 34;
  constexpr int kQuestionLineGap = 3;  // between the two lines of a long question
  constexpr int kHalvesTop = 44;
  constexpr int kHalvesHeight = 104;

  display.canvasClear();

  // Countdown on the right; the question takes the rest of the top row.
  char countdown[16] = "";
  if (askState.pending()) {
    char remaining[12];
    formatDuration(askState.remainingSeconds(nowMs), remaining, sizeof(remaining));
    std::snprintf(countdown, sizeof(countdown), "%s", remaining);
  }
  const int countdownW = textWidth(display, countdown, kSmallScale);
  textRight(display, countdown, width - kMargin, 12, dim);
  const int questionW = width - 3 * kMargin - countdownW;
  const char *question = askState.question();
  if (allInTinySet(question)) {
    const size_t length = std::strlen(question);
    int scale = 4;
    while (scale > kSmallScale && tinyTextWidth(length, scale) > questionW) {
      --scale;
    }
    if (tinyTextWidth(length, scale) <= questionW) {
      textLeft(display, question, kMargin, 4 + (kQuestionHeight - kTinyGlyphHeight * scale) / 2, word,
               scale);
    } else {
      // Too long for one line even at the smallest scale (kMaxQuestionChars is
      // more than fits beside the countdown): two lines, never off the screen.
      const size_t perLine =
          static_cast<size_t>(std::max(1, questionW / (kTinyGlyphAdvance * kSmallScale)));
      const size_t first = twoLineBreak(question, perLine);
      char line[kMaxQuestionChars + 1];
      copyText(line, std::min(sizeof(line), first + 1), question);
      textLeft(display, line, kMargin, kTopRowY, word);
      const char *rest = question + first;
      while (*rest == ' ') {
        ++rest;
      }
      copyText(line, std::min(sizeof(line), perLine + 1), rest);  // clipped if it still overflows
      textLeft(display, line, kMargin, kTopRowY + kSmallHeight + kQuestionLineGap, word);
    }
  } else {
    drawLarge(display, question, kMargin, questionW, 4, kQuestionHeight, word, questionW);
  }

  display.canvasFillRect(0, kHalvesTop - 4, width, 1, dim);
  display.canvasFillRect(kAskSplitX - 1, kHalvesTop, 2, kHalvesHeight, dim);

  for (int side = 0; side < 2; ++side) {
    const int left = side == 0 ? 0 : kAskSplitX;
    const int halfWidth = side == 0 ? kAskSplitX - 1 : width - kAskSplitX;
    const bool chosen = flashSide == side;
    uint16_t ink = flashSide >= 0 && !chosen ? dim : word;
    if (chosen && flashOn && allInTinySet(askState.option(side))) {
      display.canvasFillRect(left + 4, kHalvesTop, halfWidth - 8, kHalvesHeight, word);
      ink = background;
    } else if (chosen) {
      outlineRect(display, left + 4, kHalvesTop, halfWidth - 8, kHalvesHeight, word);
    }
    drawLarge(display, askState.option(side), left, halfWidth, kHalvesTop, kHalvesHeight, ink,
              halfWidth - 4 * kMargin);
  }

  const char *hint = flashSide >= 0 ? "ANSWER SENT" : "TAP A SIDE, OR TILT THAT END DOWN AND HOLD";
  textCentered(display, hint, width / 2, kFooterY, dim, kSmallScale);
  display.canvasFlush();
}

void calibrate(DisplayManager &display, bool flatNow) {
  display.canvasClear();
  display.canvasTinyTextCentered("LAY ME FLAT, SCREEN UP, AND TAP", 34, display.themeWord(), 3);
  display.canvasTinyTextCentered("ONCE, SO FACE-DOWN CAN MEAN DO NOT DISTURB", 76, display.themeDim(),
                                 kSmallScale);
  display.canvasTinyTextCentered(flatNow ? "FLAT - TAP NOW" : "NOT FLAT YET", 108,
                                 flatNow ? display.themeWord() : display.themeFocus(), kSmallScale);
  display.canvasTinyTextCentered("NO TAP: SKIPPED FOR NOW, ASKED AGAIN NEXT TIME", 140,
                                 display.themeDim(), kSmallScale);
  display.canvasFlush();
}

void dark(DisplayManager &display) {
  display.canvasFillRect(0, 0, display.canvasWidth(), display.canvasHeight(), 0x0000);
  display.canvasFlush();
}

}  // namespace lab::pager::screens
