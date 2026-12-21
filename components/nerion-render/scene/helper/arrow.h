/**
 * @file arrow.h
 * @brief Display a directed vector with an adjustable conical tip.
 */

#ifndef NXR_RENDER_SCENE_HELPER_ARROW_H
#define NXR_RENDER_SCENE_HELPER_ARROW_H

#include "../../renderable/line.h"
#include "../mesh.h"

namespace XOS::Nerion {

/**
 * @brief Display a directed vector with an adjustable conical tip.
 * @details Attach to a Scene with CreateChild<ArrowHelper>().
 */
class ArrowHelper final : public Object3D {
public:

    /**
     * @brief Create an arrow whose base is at origin in the parent's coordinates.
     * @param direction Nonzero direction, normalized internally.
     * @param origin Start point.
     * @param length Total length.
     * @param color Shaft and tip tint.
     * @param headLength Optional tip length, defaulting to one fifth of the total.
     * @param headWidth Optional base diameter, defaulting to one fifth of the tip length.
     */
    explicit ArrowHelper(
        Vec3                 direction  = {0, 0, 1},
        Vec3                 origin     = {},
        float                length     = 1,
        Color                color      = {1, 1, 0},
        std::optional<float> headLength = {},
        std::optional<float> headWidth  = {});

    /**
     * @brief Aim the local positive Y axis without changing the base position.
     * @param direction Nonzero finite direction in parent coordinates.
     */
    void SetDirection(Vec3 direction);

    /**
     * @brief Resize both parts of the arrow.
     * @param length Positive total length.
     * @param headLength Optional positive tip length up to the total length.
     * @param headWidth Optional positive tip diameter.
     */
    void SetLength(
        float                length,
        std::optional<float> headLength = {},
        std::optional<float> headWidth  = {});

    /**
     * @brief Apply a new tint to both parts.
     * @param color Linear RGB and opacity.
     */
    void SetColor(Color color);

private:

    /**
     * @brief Owned shaft and cone, independently scaled along local Y.
     */
    std::shared_ptr<Line> shaft_;
    std::shared_ptr<Mesh> head_;
};

}  // namespace XOS::Nerion
#endif
