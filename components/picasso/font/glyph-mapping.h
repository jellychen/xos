/**
 * @file glyph-mapping.h
 * @brief A font's cached character mapping and native horizontal advance.
 */

#ifndef XOS_PICASSO_FONT_GLYPH_MAPPING_H
#define XOS_PICASSO_FONT_GLYPH_MAPPING_H

#include <cstdint>

namespace XOS::Picasso {

/**
 * @brief Fixed-size lookup result shared by glyph lookup and text measurement.
 */
struct GlyphMapping {
    /**
     * @brief Unicode scalar, with an out-of-range sentinel for an unused slot.
     */
    char32_t scalar_ = 0x110000;

    /**
     * @brief Glyph index in the selected font, or zero for a missing glyph.
     */
    std::uint16_t glyph_ = 0;

    /**
     * @brief Unhinted horizontal advance in the font's design units.
     */
    std::uint16_t advance_units_ = 0;
};

}

#endif
