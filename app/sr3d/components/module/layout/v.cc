/**
 * @file v.cc
 * @brief Compose aligned rows, fixed overlays and short UI transitions.
 */

#include "v.h"

namespace XOS::Sr3d::Detail {
Node HeaderDivider() {
    return Build::Column().Width(1).Height(8).Background(Tone("#494a4d", "#d0d6df"));
}

/**
 * @brief Center one horizontal run of controls.
 * @param gap Space between adjacent items in logical points.
 * @return A detached declaration owned by the caller.
 */
Node Row(float gap) {
    return Build::Row().Gap(gap).Attr("align-items", "center");
}

/**
 * @brief Consume the remaining flexible extent.
 * @return A detached declaration owned by the caller.
 */
Node Space() {
    return Build::Column().Grow(1).Attr("flex-basis", 0);
}

/**
 * @brief Declare a fixed overlay inside its local parent.
 * @param x Left offset in points.
 * @param y Top offset in points.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @return A detached declaration owned by the caller.
 */
Node At(float x, float y, float width, float height) {
    return Build::Column()
        .Attr("position", "absolute")
        .Attr("left", x)
        .Attr("top", y)
        .Width(width)
        .Height(height);
}

/**
 * @brief Fade incoming content without shifting its hit target.
 * @param content Child declaration transferred into this container.
 * @param enabled Whether the control accepts input.
 * @return A detached declaration owned by the caller.
 */
Node Fade(Node&& content, bool enabled) {
    /*
     * Skip animation when the platform requests reduced motion.
     */
    if (enabled) {
        content.Opacity(.58f).Animate("opacity(1) duration(165) ease(out)");
    }
    return std::move(content);
}

/**
 * @brief Separate adjacent rows with a single logical pixel.
 * @return A detached declaration owned by the caller.
 */
Node Divider() {
    return Build::Column().Height(1).Background(Tone("#39393d", "#dde2e9"));
}

}
