/**
 * @file trace-closure-scratch.h
 * @brief Reusable CPU storage for independent BSDFs at one path vertex.
 */

#ifndef NXR_RENDER_TRACER_TRACE_CLOSURE_SCRATCH_H
#define NXR_RENDER_TRACER_TRACE_CLOSURE_SCRATCH_H

#include "trace-lobe.h"
#include "trace-node.h"

#include <glm/vec4.hpp>

#include <limits>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief One worker's closure storage, empty for a single native surface.
 * @details Owned by a tile worker or a parallel shading range. No per-ray heap
 * ownership and no sharing between concurrent paths.
 */
struct TraceClosureScratch {
    /**
     * @brief Borrowed CPU hierarchy for visibility probes. Empty outside path integration.
     */
    std::span<const TraceNode> nodes_;

    /**
     * @brief Absolute sample, pixel scramble and depth of the current path vertex.
     * @details Receiver and direct emitter use a dedicated sequence independent of transport.
     */
    unsigned sample_{}, pixel_seed_{}, bounces_{};

    /**
     * @brief Smallest directional density encountered on this path, infinite at the camera.
     * @details Broad scattering disables the expensive local normal estimator.
     */
    float minimum_pdf_{std::numeric_limits<float>::infinity()};

    /**
     * @brief Positive sampling masses, normalized after every leaf has been evaluated.
     */
    std::vector<TraceLobe> lobes_;

    /**
     * @brief The current mixture has portals and no conventional surface to shade.
     */
    bool portal_only_{};

    /**
     * @brief Filtered RGBA views shared by the weights and leaf programs at a hit.
     * @details After the lobes are resolved, a sampled emitter may overwrite these values.
     */
    std::vector<glm::vec4> masks_;
};

}

#endif
