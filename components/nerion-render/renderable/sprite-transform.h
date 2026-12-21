/**
 * @file sprite-transform.h
 * @brief Resolve camera-facing sprite axes for rendering and picking.
 */

#ifndef NXR_RENDER_RENDERABLE_SPRITE_TRANSFORM_H
#define NXR_RENDER_RENDERABLE_SPRITE_TRANSFORM_H

#include "../core/matrix.h"

#include <glm/vec2.hpp>

#include <optional>

namespace XOS::Nerion {
class Sprite;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Read the magnitudes used by the sprite's camera-facing axes.
 * @param world Sprite's accumulated node transform.
 * @return Width and height before camera-dependent size scaling.
 */
[[nodiscard]] glm::vec2 SpriteWorldScale(const Matrix& world) noexcept;

/**
 * @brief Construct the model matrix of the centered sprite rectangle.
 * @param sprite Source of anchor, in-plane rotation and attenuation policy.
 * @param world Sprite's accumulated scene transform.
 * @param view Rigid world-to-camera transform.
 * @param orthographic Whether camera projection preserves size over depth.
 * @return Model used by the color pass, or no model when coverage is degenerate.
 */
[[nodiscard]] std::optional<Matrix> SpriteModel(
    const Sprite& sprite,
    const Matrix& world,
    const Matrix& view,
    bool          orthographic) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
