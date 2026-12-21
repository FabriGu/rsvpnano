#include "lab/keepsake/core/ReturnPoint.h"

#include <cstring>

namespace lab::keepsake {

bool returnPointValid(const ReturnPoint &point) {
  return point.version == kReturnPointVersion && point.origPath[0] != '\0' &&
         std::memchr(point.origPath, '\0', sizeof(point.origPath)) != nullptr &&
         std::memchr(point.destPath, '\0', sizeof(point.destPath)) != nullptr;
}

bool nearJumpTarget(uint32_t position, uint32_t jumpIndex) {
  if (position == kNoPosition || jumpIndex == kNoPosition) {
    return false;
  }
  const uint32_t distance = position > jumpIndex ? position - jumpIndex : jumpIndex - position;
  return distance <= kReturnNearWords;
}

bool returnRestoresDest(const ReturnPoint &point, uint32_t destNow) {
  return point.destPath[0] != '\0' && std::strcmp(point.destPath, point.origPath) != 0 &&
         nearJumpTarget(destNow, point.jumpIndex);
}

uint32_t returnDestIndex(const ReturnPoint &point) {
  return point.destSaved == kNoPosition ? 0 : point.destSaved;
}

}  // namespace lab::keepsake
