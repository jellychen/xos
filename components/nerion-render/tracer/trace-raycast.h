/**
 * @file trace-raycast.h
 * @brief Retain one complete material ray query across scalar SVM output reads.
 */

#ifndef NXR_RENDER_TRACER_TRACE_RAYCAST_H
#define NXR_RENDER_TRACER_TRACE_RAYCAST_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache a hit or a miss on the stack for the lifetime of one shading point.
 * @details The owning endpoint fixes the originating primitive and scene revision.
 * Position and direction are the authored world-space values before any normalization.
 */
struct TraceRaycast {
    /**
     * @brief Origin, parametric heading and inclusive upper bound of the requested ray.
     */
    glm::vec3 position_, direction_;
    float     distance_;

    /**
     * @brief Restrict eligible triangles to the originating object placement.
     */
    bool only_local_;

    /**
     * @brief Whether the closest hit belongs to the originating object placement.
     */
    bool self_hit_{};

    /**
     * @brief Ray parameter of the closest hit. A negative sentinel distinguishes a miss from zero.
     */
    float hit_distance_{-1.f};

    /**
     * @brief Oriented world-space smooth normal, or zero when no surface was found.
     */
    glm::vec3 normal_{};

    /**
     * @brief Select one output without issuing a second traversal.
     * @param output Hit, self, distance or normal XYZ, numbered zero through five.
     * @return Requested scalar, retaining the input distance on a miss and zero for unknown slots.
     */
    [[nodiscard]] float Read(unsigned output) const noexcept {
        switch (output) {
        case 0:  return float(hit_distance_ >= 0.f);
        case 1:  return float(self_hit_);
        case 2:  return hit_distance_ >= 0.f ? hit_distance_ : distance_;
        case 3:  return normal_.x;
        case 4:  return normal_.y;
        case 5:  return normal_.z;
        default: return 0.f;
        }
    }
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_RAYCAST_H
