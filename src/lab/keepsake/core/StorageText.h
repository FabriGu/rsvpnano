#pragma once

#include <cstddef>
#include <cstdint>

// The reader does not hold text as UTF-8. Books are converted on load to one
// byte per character (src/text/LatinText.h): ASCII, most of Latin-1, and
// "custom slots" for Czech, Polish, Hungarian, Turkish, Baltic and Romanian
// letters plus the Spanish inverted marks. Some slots sit below 0x20
// (0x01-0x08 and 0x0E-0x17), where a text file would have control characters.
//
// Keepsakes keeps every kept word in that encoding, because the deck draws
// with the reader's fonts and a jump compares the stored first word with the
// reader's own. Only the Markdown export, which is read on a computer, is
// converted to UTF-8. This file is the Arduino-free copy of the table; the
// host test checks it against LatinText.h byte by byte.
namespace lab::keepsake {

// A letter or mark stored below 0x20. Never to be treated as a control character.
bool isStorageLetterByte(unsigned char byte);

// The Unicode code point a storage byte stands for; 0 for bytes that are not
// characters (real control bytes). Every result is below 0x800.
uint16_t storageCodepoint(unsigned char byte);

// Bytes `byte` takes as UTF-8: 1 or 2, or 0 when it is not a character.
size_t storageUtf8Length(unsigned char byte);

// Writes `byte` as UTF-8 (no terminator). `out` must have storageUtf8Length() bytes.
size_t storageToUtf8(unsigned char byte, char *out);

}  // namespace lab::keepsake
