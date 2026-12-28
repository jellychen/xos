/**
 * @file v.cc
 * @brief Render a packaged vector glyph.
 */

#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Render a packaged vector glyph.
 * @param icon Packaged SVG stem.
 * @param size Size in logical points.
 * @param foreground Theme glyph or an explicit ink over photographs.
 * @return A detached declaration owned by the caller.
 */
Node Icon(Key icon, float size, SkColor foreground) {
    const auto ink = icon == "wordmark" ? PaintTone(0xfff6f7fa, 0xff191e27)
                                        : foreground;
    return Build::View("SvgView")
        .Attr("svg", LoadIconSource(icon, ink))
        .Width(size)
        .Height(size);
}

}
