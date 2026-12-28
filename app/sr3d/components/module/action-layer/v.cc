/**
 * @file v.cc
 * @brief Place a focusable hit target over a composed label without obscuring it.
 */

#include "v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Place a focusable hit target over a composed label without obscuring it.
 * @param title Accessible caption.
 * @param action Activation callback.
 * @return Detached layout declaration.
 */
Node ActionLayer(Key title, const Click& action) {
    return HitSurface(action)
        .Attr("position", "absolute")
        .Attr("left", 0)
        .Attr("top", 0)
        .Width("100%")
        .Height("100%")
        .Attr("accessibility-label", Translate(title))
        .Attr("hover-background", Tone("#15ffffff", "#10243d5a"))
        .Attr("focus-background", Tone("#18ffffff", "#10243d5a"))
        .Attr("pressed-background", "#35172437");
}

}
