/**
 * @file trace-bevel.h
 * @brief Cache the complete result of one geometric smoothing query.
 */

#ifndef NXR_RENDER_TRACER_TRACE_BEVEL_H
#define NXR_RENDER_TRACER_TRACE_BEVEL_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Record the last Bevel invocation on one shading endpoint.
 * @details Scene, placement, position and path dimensions are fixed by the endpoint.
 * A linked custom normal is applied after this query and is independent of these inputs.
 */
struct TraceBevel {
    /**
     * @brief Oriented shading normal for fallback and geometric normal for the disk frame.
     */
    glm::vec3 normal_, geometric_;

    /**
     * @brief Positive world-space radius and number of disk samples.
     */
    float    radius_;
    unsigned samples_;

    /**
     * @brief Whether the receiver was hit on its front face.
     */
    bool front_;

    /**
     * @brief Complete world normal shared by the three scalar output lanes.
     */
    glm::vec3 result_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_BEVEL_H
