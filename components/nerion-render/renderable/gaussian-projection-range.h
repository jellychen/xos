/**
 * @file gaussian-projection-range.h
 * @brief Visible prefix and sort bounds produced by one contiguous Gaussian projection task.
 */

#ifndef NXR_RENDER_RENDERABLE_GAUSSIAN_PROJECTION_RANGE_H
#define NXR_RENDER_RENDERABLE_GAUSSIAN_PROJECTION_RANGE_H

#include <glm/vec3.hpp>

#include <cstddef>
#include <limits>

namespace XOS::Nerion {

/**
 * @brief Independent reduction data for projecting a block of source instances.
 */
struct GaussianProjectionRange {
    /**
     * @brief Visible records written at the start of this block's sort storage.
     */
    std::size_t visible_{};

    /**
     * @brief Object-space bounds used to order the complete cloud against nearby draws.
     */
    glm::vec3 minimum_{std::numeric_limits<float>::infinity()};
    glm::vec3 maximum_{-std::numeric_limits<float>::infinity()};
};

}  // namespace XOS::Nerion
#endif
