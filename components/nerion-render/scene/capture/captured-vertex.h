/**
 * @file captured-vertex.h
 * @brief World-space shading attributes captured from geometry.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURED_VERTEX_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURED_VERTEX_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Post-deformation vertex attributes for surface interpolation.
 */
struct CapturedVertex {
    /**
     * @brief Unit world normal and tangent where provided, and UV-frame handedness.
     */
    glm::vec3 normal_{}, tangent_{};
    float     tangent_sign_{};

    /**
     * @brief Linear vertex tint and alpha.
     */
    glm::vec4 color_{1};

    /**
     * @brief Primary and optional secondary UV channels.
     */
    std::array<glm::vec2, 4> uv_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_CAPTURE_CAPTURED_VERTEX_H
