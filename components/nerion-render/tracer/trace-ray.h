/**
 * @file trace-ray.h
 * @brief Portable closest-hit ray input.
 */

#ifndef NXR_RENDER_TRACER_TRACE_RAY_H
#define NXR_RENDER_TRACER_TRACE_RAY_H

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief World-space ray with a closed minimum and open maximum distance.
 */
struct alignas(16) TraceRay {
    /**
     * @brief World origin in XYZ and minimum distance in W.
     */
    glm::vec4 origin_;

    /**
     * @brief Unit heading in XYZ and maximum distance in W.
     */
    glm::vec4 direction_;
};

static_assert(sizeof(TraceRay) == 32);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_RAY_H
