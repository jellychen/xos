/**
 * @file trace-scatter-sample.h
 * @brief One direction sampled from the tracer's surface scattering model.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SCATTER_SAMPLE_H
#define NXR_RENDER_TRACER_TRACE_SCATTER_SAMPLE_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Sampled direction and the throughput multiplier of a discrete scattering event.
 */
struct TraceScatterSample {
    /**
     * @brief Unit direction and conditional throughput used by a delta lobe.
     */
    glm::vec3 direction_{}, weight_{1};

    /**
     * @brief Whether the direction has discrete probability mass.
     */
    bool delta_{};

    /**
     * @brief True when the reflection sampler selected the diffuse lobe.
     */
    bool diffuse_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_SCATTER_SAMPLE_H
