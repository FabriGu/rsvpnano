#include "lab/keepsake/core/ReturnPoint.h"

#include <cstring>

namespace lab::keepsake {

namespace {

bool samePath(const char *a, const char *b) {
  return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

void copyPathInto(char (&out)[kMaxPathBytes], const char *path) {
  std::strncpy(out, path == nullptr ? "" : path, kMaxPathBytes - 1);
  out[kMaxPathBytes - 1] = '\0';
}

}  // namespace

const char *returnDestPath(const ReturnPoint &point) {
  return point.destPath[0] != '\0' ? point.destPath : point.origPath;
}

bool returnIsSameBook(const ReturnPoint &point) {
  return samePath(returnDestPath(point), point.origPath);
}

uint32_t returnDestIndex(const ReturnPoint &point) {
  if (returnIsSameBook(point)) {
    return point.origIndex;
  }
  return point.destIndex == kNoPosition ? 0 : point.destIndex;
}

bool nearJumpTarget(uint32_t position, uint32_t jumpIndex) {
  if (position == kNoPosition || jumpIndex == kNoPosition) {
    return false;
  }
  const uint32_t distance = position > jumpIndex ? position - jumpIndex : jumpIndex - position;
  return distance <= kReturnNearWords;
}

ReturnPlan planReturn(const ReturnPoint &point, uint32_t origNow, uint32_t destNow) {
  ReturnPlan plan;
  if (!point.valid || point.origPath[0] == '\0') {
    return plan;
  }
  const bool sameBook = returnIsSameBook(point);
  if (!sameBook && nearJumpTarget(destNow, point.jumpIndex)) {
    ReturnStep &restore = plan.steps[plan.count++];
    restore.path = point.destPath;
    restore.index = returnDestIndex(point);
    restore.stayInLab = true;
  }
  ReturnStep &home = plan.steps[plan.count++];
  home.path = point.origPath;
  // In another book, the origin kept its own place: the stored word if nobody
  // touched it, something newer if the reader has been back. In the same book
  // the stored word is the only record of the old place.
  home.index = (sameBook || origNow == kNoPosition) ? point.origIndex : origNow;
  home.stayInLab = false;
  return plan;
}

bool returnNeedsConfirm(const ReturnPoint &point, uint32_t destNow) {
  return point.valid && returnIsSameBook(point) && !nearJumpTarget(destNow, point.jumpIndex);
}

JumpPlan planJump(const ReturnPoint &existing, const JumpInput &in, ReturnPoint &updated) {
  JumpPlan plan;
  updated = existing;
  if (!in.haveCurrent) {
    return plan;  // demo text open: no place to lose
  }

  const bool hadPoint = existing.valid && existing.origPath[0] != '\0';
  const char *oldDest = hadPoint ? returnDestPath(existing) : "";
  const bool oldDestNear = hadPoint && nearJumpTarget(in.oldDestSaved, existing.jumpIndex);
  const bool away = oldDestNear && samePath(in.currentPath, oldDest);
  const bool intoOldDest = hadPoint && samePath(in.destPath, oldDest);

  if (!away) {
    // Not where the last jump left the reader (or no jump before): this is
    // the place to come back to.
    copyPathInto(updated.origPath, in.currentPath);
    updated.origIndex = in.currentIndex;
  }

  plan.restoreOldDestination = oldDestNear && !intoOldDest;

  copyPathInto(updated.destPath, in.destPath);
  updated.destIndex = (intoOldDest && oldDestNear) ? existing.destIndex : in.destSaved;
  if (samePath(updated.destPath, updated.origPath)) {
    if (away && !returnIsSameBook(existing)) {
      // Peeking in another book and now jumping home into the origin's book:
      // its own saved place is the one to come back to.
      updated.origIndex = in.destSaved == kNoPosition ? existing.origIndex : in.destSaved;
    }
    updated.destIndex = updated.origIndex;  // one book, one old place
  }
  updated.jumpIndex = in.jumpIndex;
  updated.valid = true;
  plan.pointChanged = true;
  return plan;
}

}  // namespace lab::keepsake
