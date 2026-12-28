/**
 * @file v.cc
 * @brief Provide a six-point overlay thumb with a full twelve-point drag target.
 */

#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a six-point overlay thumb with a full twelve-point drag target.
 * @param id Stable ID for preserving the scroll position.
 * @return A detached declaration owned by the caller.
 */
Node ScrollPane(Key id) {
    return Build::ScrollView()
        .Id(id)
        .Attr("smooth-scrolling", true)
        .Attr("clip-to-outline", true)
        .Attr("hover-background", "transparent")
        .Attr("scrollbar-track-color", "transparent")
        .Attr("scrollbar-hover-only", true)
        .Attr("scrollbar-thumb-color", Tone("#84868d", "#465365"))
        .Attr("scrollbar-thumb-hover-color", Tone("#a2a5ac", "#465365"))
        .Attr("scrollbar-thumb-drag-color", Tone("#c1c5ce", "#465365"));
}

}
