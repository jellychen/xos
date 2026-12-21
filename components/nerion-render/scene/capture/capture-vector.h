/**
 * @file capture-vector.h
 * @brief Convert scene attributes to packed world-space math inputs.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURE_VECTOR_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURE_VECTOR_H

#include "../../core/vec3.h"

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Convert Nerion's authored vector to the renderer's math format.
 * @param value World vector or local vertex attribute.
 * @return Three packed components.
 */
[[nodiscard]] inline glm::vec3 CaptureVector(Vec3 value) noexcept {
    return {value.x_, value.y_, value.z_};
}

}  // namespace XOS::Nerion::Detail

#endif
