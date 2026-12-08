/**
 * @file font.h
 * @brief Fixed-width ASCII glyph data for the desktop.
 */

#ifndef MINIOS_GFX_FONT_H
#define MINIOS_GFX_FONT_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Gets the public-domain 8-by-8 bitmap for an ASCII character.
 * @param character Printable ASCII byte, or any byte for a fallback glyph.
 * @return Eight immutable rows, with the leftmost pixel in the low bit.
 */
[[nodiscard]] const uint8_t* GetGlyph(unsigned char character) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
