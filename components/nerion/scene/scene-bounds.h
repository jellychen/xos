/**
 * @file scene-bounds.h
 * @brief World-space bounds of triangle vertices and point centers in a scene subtree.
 */

#ifndef NXR_SCENE_SCENE_BOUNDS_H
#define NXR_SCENE_SCENE_BOUNDS_H

#include "../core/vec3.h"

#include <optional>

namespace XOS::Nerion {

class Object3D;

/**
 * @brief Axis-aligned world-space bound of the transformed base geometry.
 */
struct SceneBounds {
    /**
     * @brief Componentwise minimum position in world space.
     */
    Vec3 minimum_;

    /**
     * @brief Componentwise maximum position in world space.
     */
    Vec3 maximum_;

    /**
     * @brief Bound the transformed base geometry and point centers of visible nodes.
     * @details For an instanced mesh, transform its local bounds once per active placement.
     * An attenuated sprite contributes a conservative world-space radius around its anchor.
     * A sprite sized independently of perspective contributes its anchor alone.
     * @return Empty for a subtree without visible geometry.
     */
    [[nodiscard]] static std::optional<SceneBounds> From(const Object3D& root);
};

}  // namespace XOS::Nerion
#endif
