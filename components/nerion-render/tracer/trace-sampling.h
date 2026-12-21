/**
 * @file trace-sampling.h
 * @brief Actual path counts and adaptive convergence reported by a trace job.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SAMPLING_H
#define NXR_RENDER_TRACER_TRACE_SAMPLING_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Sampling reported at a preview or at successful completion.
 */
struct TraceSampling {
    /**
     * @brief Minimum, maximum and average completed samples per pixel.
     */
    unsigned min_spp_{}, max_spp_{};
    double   average_spp_{};

    /**
     * @brief Total primary paths and pixels in tiles that reached the requested precision.
     */
    std::uint64_t paths_{}, converged_pixels_{};

    /**
     * @brief True when every pixel met the adaptive criterion.
     */
    bool target_met_{};
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_SAMPLING_H
