/**
 * @file trace-closure-scratch.h
 * @brief Reusable CPU storage for independent BSDFs at one path vertex.
 */

#ifndef NXR_RENDER_TRACER_TRACE_CLOSURE_SCRATCH_H
#define NXR_RENDER_TRACER_TRACE_CLOSURE_SCRATCH_H

#include "trace-lobe.h"

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief One worker's closure storage, empty for a single native surface.
 * @details Owned by a tile worker or a parallel shading range. No per-ray heap
 * ownership and no sharing between concurrent paths.
 */
struct TraceClosureScratch {
    /**
     * @brief Positive sampling masses, normalized after every leaf has been evaluated.
     */
    std::vector<TraceLobe> lobes_;

    /**
     * @brief Shared UV factors. Direct emitter evaluation may reuse them after setup.
     */
    std::vector<float> masks_;
};

}

#endif
