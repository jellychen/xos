/**
 * @file light-badge.h
 * @brief Reusable screen-space surfaces for light controls.
 */
#ifndef NXR_RENDERABLE_LIGHT_BADGE_H
#define NXR_RENDERABLE_LIGHT_BADGE_H

#include "guide-frame.h"

namespace XOS::Nerion::Detail {

/** @brief Control role determines contrast and apparent size at any camera scale. */
enum class LightBadge {
    SOURCE,
    SELECTED,
    ENERGY,
    GRIP,
    TARGET
};

/**
 * @brief Draw a faint diffuser at the physical extent of the area light.
 * @param frame Active editor pass.
 * @param contour Unit plane to clip space.
 * @param opacity Inherited overlay opacity.
 */
void DrawLightPanel(const GuideFrame& frame, const Matrix& contour, float opacity);

/**
 * @brief Append one antialiased disc using a shared radial mesh.
 * @param frame Active editor pass.
 * @param center Logical position in the viewport.
 * @param role Surface and outline style.
 * @param opacity Inherited overlay opacity.
 */
void DrawLightBadge(const GuideFrame& frame, glm::vec2 center, LightBadge role, float opacity);

}
#endif
