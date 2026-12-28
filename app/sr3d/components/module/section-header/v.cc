/**
 * @file v.cc
 * @brief Align inspector headings and their accessories across workspaces.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Fit a static heading in the space left by independent actions.
 * @param title Localized name or display text.
 * @param icon White SVG icon key.
 * @return A flexible leading header region.
 */
Node SectionHeader(Key title, Key icon) {
    return Row(7)
        .Height(28)
        .Grow(1)
        .Attr("flex-basis", 0)
        .Children(
            Icon(icon, 15),
            Label(title, kHeadingSize, Tone("#f4f4f6", "#242831"))
                .Attr("text-vertical-align", "ink-center")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"));
}
}
