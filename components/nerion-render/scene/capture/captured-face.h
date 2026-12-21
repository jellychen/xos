/**
 * @file captured-face.h
 * @brief Shading indices associated with a triangle query result.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURED_FACE_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURED_FACE_H

#include <glm/vec3.hpp>

#include <array>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief References the vertices and draw that own a world-space triangle.
 */
struct CapturedFace {
    /**
     * @brief Indices in the shared transformed attribute stream.
     */
    std::array<std::uint32_t, 3> vertices_;

    /**
     * @brief Draw whose material and instance tint are used at a hit.
     */
    std::uint32_t draw_;

    /**
     * @brief World geometric normal with mirrored transforms accounted for.
     */
    glm::vec3 normal_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_CAPTURE_CAPTURED_FACE_H
