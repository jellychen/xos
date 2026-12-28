/**
 * @file registration.h
 * @brief Project the inspection texture and its targets through the same viewport.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_LAYOUT_REGISTRATION_H
#define APP_SR3D_COMPONENTS_MODULE_LAYOUT_REGISTRATION_H

#include "include/core/SkRect.h"

#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compute the rectangle of the authored orthographic diagnostic map.
 * @param width Canvas width in logical points.
 * @param height Canvas height in logical points.
 * @return Projected image rectangle relative to the canvas.
 */
[[nodiscard]] inline SkRect InspectionMap(float width, float height) {
    const float scale = std::min((height - 130) / 578.f, (width - 132) / 840.f);
    return SkRect::MakeXYWH(
        width * .5f + 6 - 390 * scale, height * .49f - 280 * scale, 770 * scale, 546 * scale);
}

}

#endif
