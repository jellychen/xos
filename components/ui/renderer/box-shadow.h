/**
 * @file box-shadow.h
 * @brief Defines a CSS-style shadow for a Skia element outline.
 */

#ifndef NXR_UI_RENDERER_BOX_SHADOW_H
#define NXR_UI_RENDERER_BOX_SHADOW_H

#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"

namespace XOS::UI {

/**
 * @brief Describes one outer or inset shadow using logical pixels.
 */
struct BoxShadow {
    /**
     * @brief Horizontal and vertical displacement from the element outline.
     */
    SkPoint offset_ = SkPoint::Make(0, 0);

    /**
     * @brief Blur radius, with zero for a hard edge.
     */
    float blur_radius_ = 0;

    /**
     * @brief Signed spread, with positive values widening the painted shadow.
     */
    float spread_ = 0;

    /**
     * @brief Shadow color in sRGB, including alpha.
     */
    SkColor color_ = SK_ColorBLACK;

    /**
     * @brief True to paint the shadow inside the element outline.
     */
    bool inset_ = false;

    /**
     * @brief Compare all shadow inputs for paint invalidation.
     * @param other Other shadow specification.
     * @return True if the two shadows describe the same paint operation.
     */
    bool operator==(const BoxShadow& other) const = default;
};

}

#endif
