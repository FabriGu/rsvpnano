#include "lab/keepsake/KeepsakeFace.h"

#include <esp_random.h>

#include "display/DisplayManager.h"
#include "lab/keepsake/KeepsakeDraw.h"
#include "lab/keepsake/KeepsakeStore.h"
#include "lab/keepsake/core/KeepsakeFormat.h"
#include "lab/ui/LabUi.h"

namespace lab::keepsake {

namespace {

constexpr int kSourceGapPx = 10;
constexpr int kEdgeMarginPx = 2;
constexpr int kTinyGlyphHeightPx = 7;  // the 5x7 font, per unit of scale

}  // namespace

// Keeps a uniform random sample of at most kFaceMaxQuotes short quotes
// (reservoir sampling), so a card with hundreds of keeps still shows old ones.
bool KeepsakeFace::collect(void *ctx, const KeepRecord &record) {
  KeepsakeFace *face = static_cast<KeepsakeFace *>(ctx);
  if (countWords(record.text) > kFaceMaxWords) {
    return true;  // too long to read at a glance
  }
  ++face->eligibleSeen_;
  if (face->quotes_.size() < kFaceMaxQuotes) {
    face->quotes_.push_back(Quote{String(record.text), String(record.title)});
    return true;
  }
  const size_t slot = face->rng_.below(static_cast<uint32_t>(face->eligibleSeen_));
  if (slot < kFaceMaxQuotes) {
    face->quotes_[slot].text = record.text;
    face->quotes_[slot].source = record.title;
  }
  return true;
}

bool KeepsakeFace::begin(Host &host) {
  end();
  if (!host.storageReady()) {
    Serial.println("[keepsake] Quotes face: no SD card");
    return false;
  }
  rng_.reseed(esp_random());
  eligibleSeen_ = 0;
  const StoreStatus status = KeepsakeStore::instance().forEach(true, collect, this);
  if (status != StoreStatus::Ok) {
    Serial.println("[keepsake] Quotes face: the card could not be read");
  }
  if (quotes_.empty()) {
    Serial.printf("[keepsake] Quotes face: no quotes of %u words or fewer\n",
                  static_cast<unsigned>(kFaceMaxWords));
    return false;
  }
  bag_.reset(quotes_.size(), rng_.next());
  drawn_ = false;
  Serial.printf("[keepsake] Quotes face: %u quote(s)\n", static_cast<unsigned>(quotes_.size()));
  return true;
}

void KeepsakeFace::update(Host &host, uint32_t nowMs) {
  if (quotes_.empty() || (drawn_ && nowMs - lastDrawMs_ < kQuoteDwellMs)) {
    return;  // a quote stays put for its whole dwell: nothing moves, nothing redraws
  }
  draw(host);
  drawn_ = true;
  lastDrawMs_ = nowMs;
}

void KeepsakeFace::end() {
  std::vector<Quote>().swap(quotes_);  // give the memory back
  drawn_ = false;
  eligibleSeen_ = 0;
}

void KeepsakeFace::draw(Host &host) {
  DisplayManager &display = host.display();
  const Quote &quote = quotes_[bag_.next()];
  const int width = display.canvasWidth();
  const int height = display.canvasHeight();
  const int textWidth = kCardTextWidthPx - 2 * kFaceShiftXPx;

  CardBox box;
  box.widthPx = textWidth;
  box.heightPx = height;
  box.maxLines = kFaceMaxLines;
  const CardLayout block = measureQuote(display, quote.text.c_str(), box);
  String source;
  if (!quote.source.isEmpty()) {
    source = display.canvasFitTinyText(tinyString((String("- ") + quote.source).c_str()), textWidth,
                                       ui::kScaleBody);
  }
  const int sourceHeight = source.isEmpty() ? 0 : kSourceGapPx + kTinyGlyphHeightPx * ui::kScaleBody;
  const int total = block.height + sourceHeight;

  // A small random offset per quote, kept on screen.
  const int shiftX = static_cast<int>(rng_.below(2 * kFaceShiftXPx + 1)) - kFaceShiftXPx;
  const int shiftY = static_cast<int>(rng_.below(2 * kFaceShiftYPx + 1)) - kFaceShiftYPx;
  int top = (height - total) / 2 + shiftY;
  if (top + total > height - kEdgeMarginPx) {
    top = height - kEdgeMarginPx - total;
  }
  if (top < kEdgeMarginPx) {
    top = kEdgeMarginPx;
  }
  const int centerX = width / 2 + shiftX;

  display.canvasClear();
  drawQuote(display, quote.text.c_str(), block, centerX, top, display.blend(display.themeWord(), kFaceTextAlpha));
  if (!source.isEmpty()) {
    const int sourceWidth = display.canvasTinyTextWidth(source, ui::kScaleBody);
    display.canvasTinyText(source, centerX - sourceWidth / 2, top + block.height + kSourceGapPx,
                           display.blend(display.themeWord(), kFaceSourceAlpha), ui::kScaleBody);
  }
  display.canvasFlush();
}

}  // namespace lab::keepsake
