/**
 * @file trace-progress.h
 * @brief A completed intermediate sample pass and its display image.
 */

#ifndef NXR_RENDER_TRACER_TRACE_PROGRESS_H
#define NXR_RENDER_TRACER_TRACE_PROGRESS_H

#include "trace-backend.h"
#include "trace-sampling.h"
#include "../core/image.h"

namespace XOS::Nerion {

/**
 * @brief A full-frame preview available after a configurable number of samples per pixel.
 */
struct TraceProgress {
    /**
     * @brief Largest completed sample count and the configured maximum per pixel.
     */
    unsigned completed_samples_{}, total_samples_{};

    /**
     * @brief Backend that intersected the rays used to produce this preview.
     */
    TraceBackend backend_{TraceBackend::AUTO};

    /**
     * @brief Tone-mapped RGBA8 preview. Denoising applies to the terminal result.
     */
    Image image_;

    /**
     * @brief Actual primary path count and convergence over the entire frame.
     */
    TraceSampling sampling_;
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_PROGRESS_H
