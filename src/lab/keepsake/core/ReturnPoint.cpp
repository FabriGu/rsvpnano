#include "lab/keepsake/core/ReturnPoint.h"

#include <cstring>

namespace lab::keepsake {

namespace {

bool samePath(const char *a, const char *b) {
  return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

}  // namespace

ReturnPlan planReturn(const ReturnPoint &point) {
  ReturnPlan plan;
  if (!point.valid || point.origPath[0] == '\0') {
    return plan;
  }
  if (point.destPath[0] != '\0' && !samePath(point.origPath, point.destPath)) {
    ReturnStep &restore = plan.steps[plan.count++];
    restore.path = point.destPath;
    // A book that had never been opened goes back to its first word.
    restore.index = point.destIndex == kNoPosition ? 0 : point.destIndex;
    restore.stayInLab = true;
  }
  ReturnStep &home = plan.steps[plan.count++];
  home.path = point.origPath;
  home.index = point.origIndex;
  home.stayInLab = false;
  return plan;
}

JumpPlan planJump(const ReturnPoint &existing, bool haveCurrentBook, const char *newDestPath) {
  JumpPlan plan;
  if (!existing.valid) {
    plan.storeOrigin = haveCurrentBook;
    plan.storeDestination = haveCurrentBook;
    return plan;
  }
  if (samePath(newDestPath, existing.origPath) || samePath(newDestPath, existing.destPath)) {
    return plan;  // both places are already written down
  }
  plan.restoreOldDestination =
      existing.destPath[0] != '\0' && !samePath(existing.destPath, existing.origPath);
  plan.storeDestination = true;
  return plan;
}

}  // namespace lab::keepsake
