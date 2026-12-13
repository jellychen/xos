/**
 * @file trace-emitters.h
 * @brief Direct sampling distribution for emissive Nerion triangles.
 */

#ifndef NXR_TRACER_TRACE_EMITTERS_H
#define NXR_TRACER_TRACE_EMITTERS_H

#include "trace-scene.h"
#include "trace-hit.h"

#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Area-density entry in the emitter selection distribution.
 */
struct TraceEmitter {
    /**
     * @brief Triangle index, area in world units, and its inclusive cumulative weight.
     */
    std::uint32_t triangle_{};
    float         area_{};
    double        cumulative_{};
};

/**
 * @brief Samples emissive geometry by approximate emitted power and evaluates matching PDFs.
 */
class TraceEmitters final {
public:

    /**
     * @brief Construct an empty emitter distribution.
     */
    TraceEmitters() = default;

    /**
     * @brief Build an area-times-luminance distribution from the captured scene.
     * @param scene Prepared world triangles and retained emissive materials.
     * @param stop Cancellation checked while building the distribution.
     */
    TraceEmitters(const TraceScene& scene, TraceStopToken stop);

    /**
     * @brief Check whether any triangle can be sampled directly as an emitter.
     * @return True when Sample() has a nonempty distribution.
     */
    [[nodiscard]] bool Available() const noexcept {
        return !entries_.empty();
    }

    /**
     * @brief Borrow the exact power distribution for a device upload.
     * @return Entries in primitive order, valid for this sampler's lifetime.
     */
    [[nodiscard]] std::span<const TraceEmitter> Entries() const noexcept {
        return entries_;
    }

    /**
     * @brief Choose a triangle and a uniform point over its area.
     * @param random Independent variates for triangle selection and barycentric coordinates.
     * @return Selected triangle and barycentric coordinates.
     */
    [[nodiscard]] TraceHit Sample(glm::vec3 random) const noexcept;

    /**
     * @brief Evaluate the emitter strategy's solid-angle density at a hit.
     * @param scene Scene supplying the oriented geometric normal.
     * @param hit Triangle, barycentrics and distance from the sampling point.
     * @param direction Unit direction from the previous vertex to the light.
     * @return Density per steradian, or zero for a nonsampled triangle.
     */
    [[nodiscard]] float Pdf(const TraceScene& scene, const TraceHit& hit, glm::vec3 direction)
        const noexcept;

private:

    /**
     * @brief Entries sorted by immutable triangle index and inclusive cumulative weight.
     */
    std::vector<TraceEmitter> entries_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_EMITTERS_H
