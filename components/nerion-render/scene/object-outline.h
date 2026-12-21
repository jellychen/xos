/**
 * @file object-outline.h
 * @brief Appearance of an opt-in Sobel contour around a rendered scene element.
 */

#ifndef NXR_RENDER_SCENE_OBJECT_OUTLINE_H
#define NXR_RENDER_SCENE_OBJECT_OUTLINE_H

#include "../core/color.h"

namespace XOS::Nerion {

/**
 * @brief Choose one terminal screen-space antialiasing effect for outlined scenes.
 */
enum class OutlineAntialiasing {
    /**
     * @brief Use the configured FXAA or SMAA, preferring FXAA when both or neither are present.
     */
    AUTO,

    /**
     * @brief Skip the terminal screen-space antialiasing of an outlined scene.
     */
    NONE,

    /**
     * @brief Use the single-pass FXAA filter.
     */
    FXAA,

    /**
     * @brief Use SMAA 1x without layering FXAA over it.
     */
    SMAA,
};

/**
 * @brief Configure a screen-space outline drawn outside a solid silhouette.
 */
struct ObjectOutline {
    /**
     * @brief Thickness in logical View pixels. A nonpositive or nonfinite width disables it.
     * @details The filter is capped at 32 physical pixels per side.
     */
    float width_{1.0f};

    /**
     * @brief Straight linear RGBA. Zero alpha disables it.
     */
    Color color_{1, 1, 1, 1};
};

}  // namespace XOS::Nerion
#endif
