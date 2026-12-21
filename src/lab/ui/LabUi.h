#pragma once

#include <Arduino.h>

#include "display/DisplayManager.h"

// The Lab's shared screen kit (docs/lab-style.md). Every number a Lab screen
// uses for layout, tint or timing is a constant here; never retype one.
// Helpers draw into the canvas and never flush: the caller flushes the band it
// changed. Colours are RGB565 from the DisplayManager theme getters.
namespace lab::ui {

// Grid (the reader chrome values from waveshare_lcd_349/BoardConfig.h).
constexpr int kScreenW = 640;
constexpr int kScreenH = 172;
constexpr int kMarginX = 12;       // READER_CHROME_MARGIN_X
constexpr int kThumbInsetX = 60;   // Bar Crawl text, held by the thumbs
constexpr int kHeaderTextY = 8;    // READER_CHROME_MARGIN_TOP: the battery badge row
constexpr int kHeaderBottom = 26;
constexpr int kBodyTop = 26;
constexpr int kBodyBottom = 146;
constexpr int kFooterTop = 146;
constexpr int kFooterTextY = 150;  // the reader footer row: 172 - 14 - 8
constexpr int kRowPitch = 22;      // = kCompactMenuRowHeight
constexpr int kBodyRowY0 = 30;     // scale-2 body rows at 30, 52, 74, 96, 118
constexpr int kRightX = kScreenW - kMarginX;  // 628: right-aligned text ends here

// Notice rows.
constexpr int kNoticeHeadY = 46;
constexpr int kNoticeDetailY = 92;
constexpr int kNoticeActionY = 118;

// Tiny-font scales: advance 6 * scale px, glyphs 7 * scale px tall.
constexpr int kScaleBody = 2;
constexpr int kScaleHeadline = 3;
constexpr int kScaleDisplay = 4;
constexpr int kTinyGlyphH = 7;     // glyph height per unit of scale

// display.blend() alphas.
constexpr uint8_t kAlphaStrong = 200;
constexpr uint8_t kAlphaMid = 130;
constexpr uint8_t kAlphaFaint = 70;

// Timing.
constexpr uint32_t kNoteMs = 1200;           // a confirmation footer note
constexpr uint32_t kProblemNoteMs = 2500;    // a problem note or notice
constexpr uint32_t kHoldMs = 800;            // hold for a secondary command
constexpr uint32_t kHoldShowMs = 200;        // the hold meter appears after this
constexpr uint32_t kConfirmTimeoutMs = 6000; // "TAP TO <VERB> - SWIPE TO CANCEL" expires
constexpr uint32_t kDegradedRotateMs = 4000; // several degraded warnings take turns
constexpr uint32_t kFrameMs = 33;            // animation: 30 fps at most

// The y of body row n (0..4).
constexpr int bodyRowY(int row) { return kBodyRowY0 + row * kRowPitch; }

// Left-aligned at (x, y). maxW 0 means "up to the right margin".
void text(DisplayManager &d, const String &s, int x, int y, uint16_t color,
          int scale = kScaleBody, int maxW = 0);
// Ends at rightX; cut to fit between the left margin and rightX.
void textRight(DisplayManager &d, const String &s, int rightX, int y, uint16_t color,
               int scale = kScaleBody);
// Centred on the screen, cut to fit inside inset on both sides.
void textCentered(DisplayManager &d, const String &s, int y, uint16_t color,
                  int scale = kScaleBody, int inset = kMarginX);

// Between a left and a right field on one header or footer row.
constexpr int kFieldGapPx = 18;

// One header or footer row at y, band not cleared: right ending at
// kScreenW - marginX (cut to half the screen), left from marginX, cut to stop
// kFieldGapPx before it. header() and footer() are this plus the clear.
void fieldRow(DisplayManager &d, int y, const String &left, uint16_t leftColor,
              const String &right, uint16_t rightColor, int marginX = kMarginX);

// The band helpers take a side margin: kMarginX, or kThumbInsetX for Bar Crawl
// (text then runs from marginX to kScreenW - marginX).
// Clears y 0..26. left in dim at (12, 8); right in rightColor ending at 628.
// right empty (or the one-argument form): the battery label in themeFooter,
// exactly where renderMenu puts it.
void header(DisplayManager &d, const String &left, const String &right, uint16_t rightColor,
            int marginX = kMarginX);
void header(DisplayManager &d, const String &left, int marginX = kMarginX);
// Clears y 146..172. left in leftColor at (12, 150); right in dim ending at 628.
void footer(DisplayManager &d, const String &left, uint16_t leftColor,
            const String &right = String(), int marginX = kMarginX);
// Clears the footer band and centres text: accent when problem, else ink.
void footerNote(DisplayManager &d, const String &text, bool problem, int marginX = kMarginX);
// canvasClear(), then headline at scale 3 (accent when problem, else ink),
// detail and action at scale 2 in dim. Empty lines are skipped.
void notice(DisplayManager &d, const String &headline, const String &detail,
            const String &action, bool problem, int marginX = kMarginX);

void outlineRect(DisplayManager &d, int x, int y, int w, int h, int thickness, uint16_t color);
// A dim outline (none when h <= 2, 1 px when h < 24, else 2 px), the inside
// filled to fraction (clamped 0..1) with fill and the rest with the background.
// Hold progress: meter(d, 0, 170, 640, 2, f, d.themeFocus()).
void meter(DisplayManager &d, int x, int y, int w, int h, float fraction, uint16_t fill);
// Clears lineY-14..lineY+14 between left-6 and right+6 and draws a 1 px dim
// line, a 21 px centre tick, 15 px ticks at +-tickG[i], and a 12x12 accent dot
// at clamp(valueG / fullG). haveValue false: "NO MOTION DATA" in accent instead
// of the dot.
void tiltRuler(DisplayManager &d, int left, int right, int lineY, const float *tickG,
               size_t tickCount, float fullG, float valueG, bool haveValue);

}  // namespace lab::ui
