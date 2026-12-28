/**
 * @file world-coordinates.h
 * @brief Texture Coordinate outputs available during world evaluation.
 */

#ifndef NXR_RENDER_SVM_NODES_WORLD_COORDINATES_H
#define NXR_RENDER_SVM_NODES_WORLD_COORDINATES_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep both sockets so a single producer can drive unrelated projections.
 */
struct WorldCoordinates {
    /**
     * @brief Position on the equirectangular bake grid.
     */
    glm::vec2 uv_;

    /**
     * @brief Direction of the world ray in the sky texture's Z-up frame.
     */
    glm::vec3 direction_;

    /**
     * @brief Undo the vertical image flip used by the panorama sampler.
     * @param projection Scene ray expressed as (x, -z, -y).
     * @return Generated vector in a right-handed coordinate system.
     */
    [[nodiscard]] static constexpr glm::vec3 Generated(glm::vec3 projection) noexcept {
        return {projection.x, projection.y, -projection.z};
    }
};

}  // namespace XOS::Nerion::Detail

#endif
