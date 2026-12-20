#include "lab/keepsake/core/StorageText.h"

namespace lab::keepsake {

namespace {

// Storage bytes 0x00-0x17 (LatinText::customSlotForCodepoint, low slots).
constexpr uint16_t kLowSlots[0x18] = {
    0,      0x010E, 0x010F, 0x011A, 0x011B, 0x0147, 0x0148, 0x0158,  // 00-07
    0x0159, 0,      0,      0,      0,      0,      0x0164, 0x0165,  // 08-0F
    0x016E, 0x016F, 0x0150, 0x0151, 0x0170, 0x0171, 0x00A1, 0x00BF,  // 10-17
};

// Storage bytes 0x80-0xBF: all repurposed, except 0xA0 (no-break space) and
// 0xAD (soft hyphen), which keep their Latin-1 meaning.
constexpr uint16_t kHighSlots[0x40] = {
    0x0152, 0x0153, 0x0141, 0x0142, 0x010C, 0x010D, 0x0160, 0x0161,  // 80-87
    0x017D, 0x017E, 0x0102, 0x0103, 0x0218, 0x0219, 0x021A, 0x021B,  // 88-8F
    0x011E, 0x011F, 0x015E, 0x015F, 0x0130, 0x0131, 0x0104, 0x0105,  // 90-97
    0x0118, 0x0119, 0x0106, 0x0107, 0x0143, 0x0144, 0x015A, 0x015B,  // 98-9F
    0x00A0, 0x0100, 0x0101, 0x0112, 0x0113, 0x0122, 0x0123, 0x012A,  // A0-A7
    0x012B, 0x0136, 0x0137, 0x013B, 0x013C, 0x00AD, 0x0145, 0x0146,  // A8-AF
    0x0116, 0x0117, 0x0179, 0x017A, 0x017B, 0x017C, 0x012E, 0x012F,  // B0-B7
    0x0172, 0x0173, 0x016A, 0x016B, 0x0110, 0x0111, 0x014A, 0x014B,  // B8-BF
};

}  // namespace

bool isStorageLetterByte(unsigned char byte) {
  return byte < 0x18 && kLowSlots[byte] != 0;
}

uint16_t storageCodepoint(unsigned char byte) {
  if (byte < 0x18) {
    return kLowSlots[byte];
  }
  if (byte < 0x20 || byte == 0x7F) {
    return 0;
  }
  if (byte < 0x80) {
    return byte;
  }
  if (byte < 0xC0) {
    return kHighSlots[byte - 0x80];
  }
  if (byte == 0xD7) {
    return 0x0166;  // T with stroke, where Latin-1 has the multiplication sign
  }
  if (byte == 0xF7) {
    return 0x0167;  // t with stroke, where Latin-1 has the division sign
  }
  return byte;  // 0xC0-0xFF: Latin-1 as is
}

size_t storageUtf8Length(unsigned char byte) {
  const uint16_t codepoint = storageCodepoint(byte);
  if (codepoint == 0) {
    return 0;
  }
  return codepoint < 0x80 ? 1 : 2;
}

size_t storageToUtf8(unsigned char byte, char *out) {
  const uint16_t codepoint = storageCodepoint(byte);
  if (codepoint == 0) {
    return 0;
  }
  if (codepoint < 0x80) {
    out[0] = static_cast<char>(codepoint);
    return 1;
  }
  out[0] = static_cast<char>(0xC0 | (codepoint >> 6));
  out[1] = static_cast<char>(0x80 | (codepoint & 0x3F));
  return 2;
}

}  // namespace lab::keepsake
