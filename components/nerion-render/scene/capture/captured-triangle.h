/**
 * @file captured-triangle.h
 * @brief Portable triangle data for world-space shading and visibility.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURED_TRIANGLE_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURED_TRIANGLE_H

#include <glm/vec4.hpp>

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Three world-space positions in a 16-byte vertex layout.
 */
struct alignas(16) CapturedTriangle {
    /**
     * @brief Positions in triangle winding order. W is padding.
     */
    std::array<glm::vec4, 3> positions_;
};

static_assert(sizeof(CapturedTriangle) == 48);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_CAPTURE_CAPTURED_TRIANGLE_H
