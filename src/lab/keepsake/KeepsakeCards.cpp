#include "lab/keepsake/KeepsakeCards.h"

#include "lab/keepsake/KeepsakeAlloc.h"
#include "lab/keepsake/KeepsakeStore.h"
#include "lab/keepsake/ReturnPointPrefs.h"

namespace lab::keepsake {

bool KeepsakeCards::allocate() {
  if (buffers_ == nullptr) {
    buffers_ = allocateBuffers<Buffers>("the keepsake deck");
  }
  return buffers_ != nullptr;
}

size_t KeepsakeCards::count() const { return (hasReturn_ ? 1 : 0) + KeepsakeStore::instance().count(); }

CardKind KeepsakeCards::kind() const {
  if (count() == 0) {
    return CardKind::None;
  }
  if (hasReturn_ && index_ == 0) {
    return CardKind::Return;
  }
  return KeepsakeStore::instance().isImported(storeIndex()) ? CardKind::Imported : CardKind::Keep;
}

void KeepsakeCards::reload(Preferences &prefs) {
  hasReturn_ = buffers_ != nullptr && loadReturnPoint(prefs, buffers_->point);
  index_ = index_ < count() ? index_ : 0;
  recordOk_ = false;
  if (buffers_ != nullptr && (kind() == CardKind::Keep || kind() == CardKind::Imported)) {
    recordOk_ = KeepsakeStore::instance().read(storeIndex(), buffers_->record);
    if (recordOk_) {
      limitWords(buffers_->record.text, kCardMaxWords, buffers_->cardText, sizeof(buffers_->cardText));
    }
  }
}

void KeepsakeCards::step(int direction, Preferences &prefs) {
  const size_t total = count();
  if (total > 1) {
    index_ = (index_ + total + (direction > 0 ? 1 : total - 1)) % total;
    reload(prefs);
  }
}

}  // namespace lab::keepsake
