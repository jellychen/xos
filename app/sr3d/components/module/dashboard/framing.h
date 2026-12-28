/**
 * @file framing.h
 * @brief Share the free camera lens and pan scale in world units.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FRAMING_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FRAMING_H

#include "include/core/SkRect.h"
#include "view-fit.h"

#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Fit the unshifted lens shared by both projections and the pan gesture.
 * @param size Logical dimensions of the canvas.
 * @param span Short side of the target plane determined by the current lens.
 * @return Lens rectangle at the default orbit radius, including clearance for the grounded sample.
 */
[[nodiscard]] inline SkRect FreeCameraFrame(SkSize size, float span = kFrameSpan) {
    /*
     * The grounded sample reaches 489 units above the XY plane. Reserve room
     * for perspective foreshortening and the toolbar even in narrow windows.
     */
    const float scale      = std::min(size.width(), size.height()) / span;
    const float halfWidth  = size.width() / (2 * scale);
    const float halfHeight = size.height() / (2 * scale);
    return SkRect::MakeLTRB(-halfWidth, -halfHeight, halfWidth, halfHeight);
}

}

#endif
