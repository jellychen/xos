/**
 * @file box-3.h
 * @brief Display the twelve edges of an explicit axis-aligned box.
 */

#ifndef NXR_RENDER_SCENE_HELPER_BOX_3_H
#define NXR_RENDER_SCENE_HELPER_BOX_3_H

#include "../../renderable/line.h"
#include "../../core/spatial/box-3.h"

namespace XOS::Nerion {

/**
 * @brief Display the twelve edges of an explicit axis-aligned box.
 * @details Attach to a Scene with CreateChild<Box3Helper>().
 */
class Box3Helper final : public Line {
public:

    /**
     * @brief Build edges in local space, with no segments for an empty box.
     * @param box Local bounds to copy.
     * @param color Line tint.
     */
    explicit Box3Helper(const Box3& box, Color color = {1, 1, 0});

    /**
     * @brief Replace the displayed bounds, preserving the helper's transform.
     * @param box New minimum and maximum.
     */
    void Update(const Box3& box);
};

}  // namespace XOS::Nerion
#endif
