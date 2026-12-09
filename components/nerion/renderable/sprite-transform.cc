/**
 * @file sprite-transform.cc
 * @brief Camera-facing sprite placement shared by drawing and ray queries.
 */

#include "sprite-transform.h"
#include "sprite.h"

#include <glm/geometric.hpp>

#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve the positive sprite dimensions after inherited transforms.
 * @param world Composed transform of the scene node.
 * @return Lengths of the local horizontal and vertical axes in world units.
 */
glm::vec2 SpriteWorldScale(const Matrix& world) noexcept {
    return {glm::length(glm::vec3{world[0]}), glm::length(glm::vec3{world[1]})};
}

/**
 * @brief Orient the shared unit rectangle to the current camera without rotating the Sprite node.
 * @param sprite Node supplying the anchor, rotation and attenuation.
 * @param world Composed transform containing the inherited origin and dimensions.
 * @param view World-to-camera transform for the current color or coverage pass.
 * @param orthographic Whether the projection already has depth-independent size.
 * @return Render model, or empty when the sprite has no finite coverage.
 */
std::optional<Matrix> SpriteModel(
    const Sprite& sprite,
    const Matrix& world,
    const Matrix& view,
    bool          orthographic) noexcept {
    auto scale = SpriteWorldScale(world);
    if (!orthographic && !sprite.material_.size_attenuation_) {
        // Cancel the division by eye depth. Each vertex of the billboard shares that depth.
        scale *= -(view * world[3]).z;
    }
    const auto& anchor = sprite.center_;
    const float angle  = sprite.material_.rotation_;
    if (!(scale.x > 0 && scale.y > 0) || !std::isfinite(scale.x) || !std::isfinite(scale.y) ||
        !std::isfinite(anchor.x_) || !std::isfinite(anchor.y_) || !std::isfinite(angle)) {
        return std::nullopt;
    }

    // The rows of a rigid view matrix are the camera's world axes.
    const glm::vec3 right{view[0][0], view[1][0], view[2][0]};
    const glm::vec3 up{view[0][1], view[1][1], view[2][1]};
    const glm::vec3 facing{view[0][2], view[1][2], view[2][2]};
    const float     cosine = std::cos(angle);
    const float     sine   = std::sin(angle);
    const auto      xAxis  = (cosine * right + sine * up) * scale.x;
    const auto      yAxis  = (cosine * up - sine * right) * scale.y;
    const auto      center =
        glm::vec3{world[3]} + (0.5f - anchor.x_) * xAxis + (0.5f - anchor.y_) * yAxis;
    return Matrix{
        glm::vec4{ xAxis, 0},
        glm::vec4{ yAxis, 0},
        glm::vec4{facing, 0},
        glm::vec4{center, 1}
    };
}

}  // namespace XOS::Nerion::Detail
