#pragma once

#include <cstddef>
#include <cstdint>

#include "lab/pager/core/AskState.h"
#include "lab/pager/core/MeterBoard.h"
#include "lab/pager/core/PagerText.h"
#include "lab/pager/core/PagerTuning.h"

namespace lab::pager {

// The scalar part of GET /status, gathered by the handler.
struct StatusHeader {
  unsigned unread = 0;
  unsigned waiting = 0;
  const char *view = "";
  bool dnd = false;
  bool faceDown = false;
  bool clock = false;
  const char *log = "";
};

// The /status document. Sized for the worst case of the field limits in
// PagerTuning.h: kMaxMeters lanes whose id, label and note are all bytes above
// 0x7E (6 bytes each as \u00XX) plus the longest question; the host test
// builds exactly that and checks it fits.
constexpr size_t kStatusReplyBytes = 4096;

void writeStatusJson(TextBuf &json, const StatusHeader &header, const MeterBoard &meters,
                     const AskState &ask, uint32_t nowMs);

}  // namespace lab::pager
