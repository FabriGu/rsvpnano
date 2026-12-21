#include "lab/ui/LabUi.h"

#include <algorithm>
#include <cmath>

namespace lab::ui {

namespace {

constexpr int kGapPx = 18;          // between a left and a right field on one row
constexpr int kTinyGlyphH = 7;
constexpr int kRulerClearHalf = 14;
constexpr int kRulerCentreHalf = 10;  // 21 px centre tick
constexpr int kRulerTickHalf = 7;     // 15 px ticks
constexpr int kRulerDot = 12;
constexpr char kNoMotionData[] = "NO MOTION DATA";

int textWidth(DisplayManager &d, const String &s, int scale) {
  return s.isEmpty() ? 0 : d.canvasTinyTextWidth(s, scale);
}

}  // namespace

void text(DisplayManager &d, const String &s, int x, int y, uint16_t color, int scale, int maxW) {
  if (s.isEmpty()) {
    return;
  }
  if (maxW <= 0) {
    maxW = kRightX - x;
  }
  d.canvasTinyText(d.canvasFitTinyText(s, maxW, scale), x, y, color, scale);
}

void textRight(DisplayManager &d, const String &s, int rightX, int y, uint16_t color, int scale) {
  if (s.isEmpty()) {
    return;
  }
  const String fitted = d.canvasFitTinyText(s, rightX - kMarginX, scale);
  d.canvasTinyText(fitted, rightX - textWidth(d, fitted, scale), y, color, scale);
}

void textCentered(DisplayManager &d, const String &s, int y, uint16_t color, int scale, int inset) {
  if (s.isEmpty()) {
    return;
  }
  const String fitted = d.canvasFitTinyText(s, kScreenW - 2 * inset, scale);
  d.canvasTinyText(fitted, (kScreenW - textWidth(d, fitted, scale)) / 2, y, color, scale);
}

void header(DisplayManager &d, const String &left, const String &right, uint16_t rightColor) {
  d.canvasFillRect(0, 0, kScreenW, kHeaderBottom, d.themeBackground());
  const bool battery = right.isEmpty();
  const String &shown = battery ? d.batteryLabel() : right;
  const uint16_t color = battery ? d.themeFooter() : rightColor;
  const String fittedRight = d.canvasFitTinyText(shown, kScreenW / 2 - kMarginX, kScaleBody);
  const int rightW = textWidth(d, fittedRight, kScaleBody);
  textRight(d, fittedRight, kRightX, kHeaderTextY, color);
  text(d, left, kMarginX, kHeaderTextY, d.themeDim(), kScaleBody,
       kRightX - kMarginX - (rightW > 0 ? rightW + kGapPx : 0));
}

void header(DisplayManager &d, const String &left) { header(d, left, String(), 0); }

void footer(DisplayManager &d, const String &left, uint16_t leftColor, const String &right) {
  d.canvasFillRect(0, kFooterTop, kScreenW, kScreenH - kFooterTop, d.themeBackground());
  const String fittedRight = d.canvasFitTinyText(right, kScreenW / 2 - kMarginX, kScaleBody);
  const int rightW = textWidth(d, fittedRight, kScaleBody);
  textRight(d, fittedRight, kRightX, kFooterTextY, d.themeDim());
  text(d, left, kMarginX, kFooterTextY, leftColor, kScaleBody,
       kRightX - kMarginX - (rightW > 0 ? rightW + kGapPx : 0));
}

void footerNote(DisplayManager &d, const String &note, bool problem) {
  d.canvasFillRect(0, kFooterTop, kScreenW, kScreenH - kFooterTop, d.themeBackground());
  textCentered(d, note, kFooterTextY, problem ? d.themeFocus() : d.themeWord());
}

void notice(DisplayManager &d, const String &headline, const String &detail, const String &action,
            bool problem) {
  d.canvasClear();
  textCentered(d, headline, kNoticeHeadY, problem ? d.themeFocus() : d.themeWord(), kScaleHeadline);
  textCentered(d, detail, kNoticeDetailY, d.themeDim());
  textCentered(d, action, kNoticeActionY, d.themeDim());
}

void outlineRect(DisplayManager &d, int x, int y, int w, int h, int thickness, uint16_t color) {
  if (w <= 0 || h <= 0 || thickness <= 0) {
    return;
  }
  const int t = std::min(thickness, std::min(w, h) / 2 + 1);
  d.canvasFillRect(x, y, w, t, color);
  d.canvasFillRect(x, y + h - t, w, t, color);
  d.canvasFillRect(x, y + t, t, h - 2 * t, color);
  d.canvasFillRect(x + w - t, y + t, t, h - 2 * t, color);
}

void meter(DisplayManager &d, int x, int y, int w, int h, float fraction, uint16_t fill) {
  if (w <= 0 || h <= 0) {
    return;
  }
  const int t = h <= 2 ? 0 : (h < 24 ? 1 : 2);
  outlineRect(d, x, y, w, h, t, d.themeDim());
  const int innerW = w - 2 * t;
  const int innerH = h - 2 * t;
  if (innerW <= 0 || innerH <= 0) {
    return;
  }
  const float f = std::isnan(fraction) ? 0.0f : std::max(0.0f, std::min(1.0f, fraction));
  const int filled = static_cast<int>(std::lround(f * static_cast<float>(innerW)));
  d.canvasFillRect(x + t, y + t, filled, innerH, fill);
  d.canvasFillRect(x + t + filled, y + t, innerW - filled, innerH, d.themeBackground());
}

void tiltRuler(DisplayManager &d, int left, int right, int lineY, const float *tickG,
               size_t tickCount, float fullG, float valueG, bool haveValue) {
  if (right <= left) {
    return;
  }
  const uint16_t dim = d.themeDim();
  const uint16_t focus = d.themeFocus();
  const int pad = kRulerDot / 2;
  d.canvasFillRect(left - pad, lineY - kRulerClearHalf, right - left + 2 * pad,
                   2 * kRulerClearHalf + 1, d.themeBackground());

  const int centre = (left + right) / 2;
  const float half = static_cast<float>(right - left) / 2.0f;
  const float full = fullG > 0.0f ? fullG : 1.0f;
  auto xFor = [&](float g) {
    const float f = std::max(-1.0f, std::min(1.0f, g / full));
    return centre + static_cast<int>(std::lround(f * half));
  };

  d.canvasFillRect(left, lineY, right - left + 1, 1, dim);
  d.canvasFillRect(centre, lineY - kRulerCentreHalf, 1, 2 * kRulerCentreHalf + 1, dim);
  for (size_t i = 0; tickG != nullptr && i < tickCount; ++i) {
    d.canvasFillRect(xFor(tickG[i]), lineY - kRulerTickHalf, 1, 2 * kRulerTickHalf + 1, dim);
    d.canvasFillRect(xFor(-tickG[i]), lineY - kRulerTickHalf, 1, 2 * kRulerTickHalf + 1, dim);
  }

  if (haveValue && !std::isnan(valueG)) {
    const int dotX = xFor(valueG);
    d.canvasFillRect(dotX - pad, lineY - pad, kRulerDot, kRulerDot, focus);
    return;
  }
  // Blank a box behind the words so the line does not strike through them.
  const int textH = kTinyGlyphH * kScaleBody;
  const int textW = textWidth(d, kNoMotionData, kScaleBody);
  const int textX = centre - textW / 2;
  d.canvasFillRect(textX - kMarginX, lineY - textH / 2 - 2, textW + 2 * kMarginX, textH + 4,
                   d.themeBackground());
  d.canvasTinyText(kNoMotionData, textX, lineY - textH / 2, focus, kScaleBody);
}

}  // namespace lab::ui
