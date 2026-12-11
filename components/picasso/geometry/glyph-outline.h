/**
 * @file glyph-outline.h
 * @brief Converts font-unit quadratic glyphs to y-down paths.
 */

#ifndef XOS_PICASSO_GEOMETRY_GLYPH_OUTLINE_H
#define XOS_PICASSO_GEOMETRY_GLYPH_OUTLINE_H

#include "path.h"
#include "../font/bytes.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Decodes and positions a glyph outline, including component glyphs.
 * @param glyphs Bounded glyf table.
 * @param offsets Bounded loca table.
 * @param longOffsets Whether offsets are 32-bit byte positions.
 * @param glyphCount Number of glyphs indexed by the loca table.
 * @param glyph Glyph index to decode.
 * @param baseline Output glyph origin with y increasing downward.
 * @param scale Positive output units per font unit.
 * @return Closed cubic path equivalent to the glyph's quadratic outline.
 */
[[nodiscard]] Path DecodeGlyphOutline(
    Bytes    glyphs,
    Bytes    offsets,
    bool     longOffsets,
    unsigned glyphCount,
    unsigned glyph,
    Point    baseline,
    double   scale);

}

#endif
