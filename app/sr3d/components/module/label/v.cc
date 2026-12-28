/**
 * @file v.cc
 * @brief Place a localized single-line caption.
 */

#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Place a localized single-line caption.
 * @param key Catalog key or literal text.
 * @param size Size in logical points.
 * @param ink Foreground color.
 * @param align Horizontal text alignment.
 * @return A detached declaration owned by the caller.
 */
Node Label(Key key, float size, Key ink, Key align) {
    return Build::Text(Translate(key))
        .FontSize(size)
        .Color(ink)
        .Height(20)
        .Attr("text-align", align)
        .Attr("wrap", false);
}

}
