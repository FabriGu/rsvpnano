#include "lab/keepsake/KeepsakeDeckView.h"

#include "lab/core/ClockMath.h"
#include "lab/core/TinyText.h"
#include "lab/hal/WallClock.h"
#include "lab/keepsake/KeepsakeDraw.h"
#include "lab/keepsake/core/CardLayout.h"
#include "lab/keepsake/core/Elapsed.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"
#include "text/TextNormalizer.h"

namespace lab::keepsake {

namespace {

constexpr char kTitle[] = "KEEPSAKES";
constexpr char kUnreadable[] = "CANNOT READ THIS KEEP";
constexpr char kUnreadableKeep[] = "HOLD TO DELETE IT";
constexpr char kUnreadableQuote[] = "CHECK QUOTES.TXT";
constexpr char kReturnHead[] = "BACK TO MY PLACE";
constexpr char kReturnAction[] = "TAP TO GO BACK - HOLD TO FORGET";
constexpr char kEmptyHead[] = "NOTHING KEPT YET";
constexpr char kEmptyDetail[] = "SHAKE WHILE READING TO KEEP A SENTENCE";
constexpr char kEmptyAction[] = "SWIPE UP OR DOWN FOR OPTIONS";
constexpr char kKnockHint[] = "ON A STAND: KNOCK TWICE";
constexpr char kImported[] = "IMPORTED QUOTE";
constexpr char kUntitled[] = "UNTITLED";
constexpr char kNoCardDetail[] = "KEEPSAKES ARE STORED ON THE CARD";
constexpr char kStorageDetail[] = "COULD NOT READ /KEEPSAKES/INDEX.TSV";
constexpr char kNoMemoryDetail[] = "THE DECK CANNOT OPEN";
constexpr char kOpening[] = "OPENING BOOK";
constexpr char kSeparator[] = " - ";
constexpr size_t kFooterMinHeadChars = 12;  // a shorter title drops the date instead
constexpr size_t kDateBytes = 24;

static_assert(core::tinyTextOk(kUnreadable) && core::tinyTextOk(kReturnAction), "tiny font");
static_assert(core::tinyTextOk(kEmptyDetail) && core::tinyTextOk(kEmptyAction), "tiny font");
static_assert(core::tinyTextOk(kKnockHint) && core::tinyTextOk(kNoCardDetail), "tiny font");
static_assert(core::tinyTextOk(kStorageDetail) && core::tinyTextOk(kNoMemoryDetail), "tiny font");
// core/ has no Arduino, so it cannot use lab::ui: tie its copies to the grid here.
static_assert(kCardTextWidthPx == ui::kScreenW - 2 * ui::kMarginX, "the card spans the margins");
static_assert(kCardAreaHeight == ui::kBodyBottom - ui::kBodyTop, "the card fills the body band");

// "/books/books/Some Book.rsvp" -> "Some Book", as the library list shows it.
String bookNameFromPath(const char *path) {
  String name(path);
  name = name.substring(name.lastIndexOf('/') + 1);
  const int dot = name.lastIndexOf('.');
  return RsvpText::normalizeDisplayText(dot > 0 ? name.substring(0, dot) : name);
}

int width(DisplayManager &d, const String &s) {
  return s.isEmpty() ? 0 : d.canvasTinyTextWidth(s, ui::kScaleBody);
}

String counter(const DeckFrame &f) {
  return String(static_cast<unsigned>(f.card + 1)) + "/" + String(static_cast<unsigned>(f.count));
}

// The quote, centred in the body band (y 26..146).
void drawCard(DisplayManager &d, const DeckFrame &f) {
  const CardLayout block = measureQuote(d, f.quote, CardBox{});
  const int area = ui::kBodyBottom - ui::kBodyTop;
  const int top = ui::kBodyTop + (block.height < area ? (area - block.height) / 2 : 0);
  drawQuote(d, f.quote, block, ui::kScreenW / 2, top, f.doomed ? d.themeDim() : d.themeWord());
}

void drawBody(DisplayManager &d, const DeckFrame &f) {
  d.canvasFillRect(0, ui::kBodyTop, ui::kScreenW, ui::kBodyBottom - ui::kBodyTop, d.themeBackground());
  const uint16_t dim = d.themeDim();
  switch (f.screen) {
    case DeckScreen::Card:
      drawCard(d, f);
      return;
    case DeckScreen::Unreadable:
      ui::textCentered(d, kUnreadable, ui::kNoticeHeadY, d.themeFocus(), ui::kScaleHeadline);
      ui::textCentered(d, f.imported ? kUnreadableQuote : kUnreadableKeep, ui::kNoticeDetailY, dim);
      return;
    case DeckScreen::Return: {
      ui::textCentered(d, kReturnHead, ui::kNoticeHeadY, f.doomed ? dim : d.themeWord(),
                       ui::kScaleHeadline);
      const String percent = String(kSeparator) + String(static_cast<unsigned>(f.returnPercent)) + "%";
      const String title = d.canvasFitTinyText(tinyString(bookNameFromPath(f.returnPath).c_str()),
                                               ui::kScreenW - 2 * ui::kMarginX - width(d, percent),
                                               ui::kScaleBody);
      ui::textCentered(d, title + percent, ui::kNoticeDetailY, dim);
      ui::textCentered(d, kReturnAction, ui::kNoticeActionY, dim);
      return;
    }
    default:
      ui::textCentered(d, kEmptyHead, ui::kNoticeHeadY, d.themeWord(), ui::kScaleHeadline);
      ui::textCentered(d, kEmptyDetail, ui::kNoticeDetailY, dim);
      ui::textCentered(d, kEmptyAction, ui::kNoticeActionY, dim);
      return;
  }
}

}  // namespace

void FooterNote::show(const char *note, NoteTone noteTone, uint32_t ms) {
  text = note;
  tone = noteTone;
  durationMs = ms;
  sinceMs = millis();  // not the loop's nowMs: opening a book can block for seconds
  Serial.printf("[keepsake] %s\n", note);
}

bool FooterNote::expired(uint32_t nowMs) {
  // elapsed(): sinceMs is millis() taken mid-loop, later than the loop's nowMs.
  if (!active() || !elapsed(nowMs, sinceMs, durationMs)) {
    return false;
  }
  clear();
  return true;
}

String keepFooter(DisplayManager &d, const KeepRecord &record, int maxWidthPx) {
  const String tail = String(kSeparator) + String(static_cast<unsigned>(record.percent)) + "%";
  String date;
  if (record.epoch >= core::kClockMinValidEpoch) {
    char formatted[kDateBytes];
    if (core::formatLocal(record.epoch, clock::tzOffsetMinutes(), false, formatted, sizeof(formatted)) > 0) {
      date = String(kSeparator) + formatted;
    }
  }
  String head = tinyString(record.title[0] != '\0' ? record.title : kUntitled);
  if (record.chapter[0] != '\0') {
    head += kSeparator;
    head += tinyString(record.chapter);
  }
  String fitted = d.canvasFitTinyText(head, maxWidthPx - width(d, tail + date), ui::kScaleBody);
  if (fitted.length() < kFooterMinHeadChars && fitted.length() < head.length()) {
    date = "";  // the title matters more than the date
    fitted = d.canvasFitTinyText(head, maxWidthPx - width(d, tail), ui::kScaleBody);
  }
  if (fitted.isEmpty()) {
    return d.canvasFitTinyText(tail.substring(sizeof(kSeparator) - 1), maxWidthPx, ui::kScaleBody);
  }
  return fitted + tail + date;
}

void drawFooterNote(DisplayManager &d, const String &note, NoteTone tone) {
  if (tone == NoteTone::Dim) {
    d.canvasFillRect(0, ui::kFooterTop, ui::kScreenW, ui::kScreenH - ui::kFooterTop, d.themeBackground());
    ui::textCentered(d, note, ui::kFooterTextY, d.themeDim());
    return;
  }
  ui::footerNote(d, note, tone == NoteTone::Accent);
}

void drawDeckHeader(DisplayManager &d, const DeckFrame &f) {
  if (f.status.isEmpty()) {
    ui::header(d, kTitle);
    return;
  }
  // The warnings are longer than header()'s half-width right field, so the
  // two fields are laid out here, on the same grid.
  d.canvasFillRect(0, 0, ui::kScreenW, ui::kHeaderBottom, d.themeBackground());
  ui::text(d, kTitle, ui::kMarginX, ui::kHeaderTextY, d.themeDim());
  ui::textRight(d, f.status, ui::kRightX, ui::kHeaderTextY, f.statusUrgent ? d.themeFocus() : d.themeDim());
}

void drawDeckFooter(DisplayManager &d, const DeckFrame &f) {
  if (!f.note.isEmpty()) {
    drawFooterNote(d, f.note, f.noteTone);
  } else {
    String left;
    uint16_t leftColor = d.themeFooter();
    const String right = f.count > 0 ? counter(f) : String();
    // Two spaces between the fields, the house separator, is wider than
    // footer()'s own gap, so footer() never cuts what is measured here.
    const int maxLeft = ui::kRightX - ui::kMarginX - width(d, right) - width(d, "  ");
    if (f.screen == DeckScreen::Card && f.record != nullptr) {
      left = f.imported ? d.canvasFitTinyText(tinyString(f.record->title[0] != '\0' ? f.record->title : kImported),
                                              maxLeft, ui::kScaleBody)
                        : keepFooter(d, *f.record, maxLeft);
    } else if (f.screen == DeckScreen::Empty && f.knockHint) {
      left = kKnockHint;
      leftColor = d.themeDim();
    }
    ui::footer(d, left, leftColor, right);
  }
  if (f.hold >= 0.0f) {
    ui::meter(d, 0, ui::kScreenH - 2, ui::kScreenW, 2, f.hold, d.themeFocus());
  }
}

void drawDeck(DisplayManager &d, const DeckFrame &f) {
  switch (f.screen) {
    case DeckScreen::NoCard:
      ui::notice(d, ui::kNoSdCard, kNoCardDetail, ui::kBackToLab, true);
      return;
    case DeckScreen::StorageError:
      ui::notice(d, ui::kStorageError, kStorageDetail, ui::kBackToLab, true);
      return;
    case DeckScreen::NoMemory:
      ui::notice(d, ui::kOutOfMemory, kNoMemoryDetail, ui::kBackToLab, true);
      return;
    case DeckScreen::Opening:
      ui::notice(d, kOpening, "", "", false);
      return;
    default:
      break;
  }
  d.canvasClear();
  drawDeckHeader(d, f);
  drawBody(d, f);
  drawDeckFooter(d, f);
}

}  // namespace lab::keepsake
