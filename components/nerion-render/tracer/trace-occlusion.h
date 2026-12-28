/**
 * @file trace-occlusion.h
 * @brief Bind CPU visibility probes to a single material evaluation.
 */

#ifndef NXR_RENDER_TRACER_TRACE_OCCLUSION_H
#define NXR_RENDER_TRACER_TRACE_OCCLUSION_H

#include "trace-bevel.h"
#include "trace-raycast.h"

#include <glm/vec3.hpp>

#include <optional>

namespace XOS::Nerion::Detail {

struct TraceClosureScratch;
struct TraceHit;
struct TraceScene;

/**
 * @brief Borrow a shading endpoint and its worker's sample state for synchronous SVM queries.
 * @details Create one context per surface or direct emitter. Never share it across workers,
 * samples or light connections. All programs for this endpoint may reuse the last estimate.
 */
struct TraceOcclusion {
    /**
     * @brief Frozen geometry, accepted primitive and worker-local sampling key.
     */
    const TraceScene&          scene_;
    const TraceHit&            hit_;
    const TraceClosureScratch& scratch_;

    /**
     * @brief Original world-space position before any surface offset.
     */
    glm::vec3 position_;

    /**
     * @brief Last request on this endpoint. Zero settings indicate an empty cache.
     */
    mutable unsigned  settings_{};
    mutable glm::vec3 normal_{};
    mutable float     distance_{}, visibility_{};

    /**
     * @brief Last material ray on this endpoint, independent of the ambient visibility cache.
     * @details Leave the payload uninitialized on paths that never request a raycast.
     */
    mutable std::optional<TraceRaycast> raycast_{};

    /**
     * @brief Optional geometric smoothing result, discarded with this endpoint.
     */
    mutable std::optional<TraceBevel> bevel_{};

    /**
     * @brief Average nearby normals on the current object using three projection axes.
     * @param context Borrowed shading endpoint, or null outside path integration.
     * @param normal Oriented world shading normal before a custom normal is applied.
     * @param geometric Oriented unit geometric normal defining the local frame.
     * @param radius World-space support of the cubic kernel.
     * @param samples Number of independent disk samples.
     * @param front Whether the receiver was entered from its front face.
     * @return Oriented world normal, or the original shading normal when smoothing is unavailable.
     */
    [[nodiscard]] static glm::vec3 Bevel(
        const void* context,
        glm::vec3   normal,
        glm::vec3   geometric,
        float       radius,
        unsigned    samples,
        bool        front) noexcept;

    /**
     * @brief Read one output of a geometric closest-hit query from a material graph.
     * @param context Borrowed endpoint for the current graph evaluation, or null without a scene.
     * @param position World-space origin. An exact endpoint match excludes the current primitive.
     * @param direction World-space ray direction whose magnitude is preserved.
     * @param distance Maximum ray parameter, inclusive. Nonpositive limits always miss.
     * @param output Zero for hit, one for self, two for distance, three through five for normal
     * XYZ.
     * @param onlyLocal Restrict intersections to the originating object placement.
     * @return Selected output, with the original distance and zero in all other channels on a miss.
     */
    [[nodiscard]] static float Raycast(
        const void* context,
        glm::vec3   position,
        glm::vec3   direction,
        float       distance,
        unsigned    output,
        bool        onlyLocal) noexcept;

    /**
     * @brief Evaluate the visible fraction of a cosine-weighted hemisphere.
     * @param context Borrowed pointer to the current endpoint, valid only during evaluation.
     * @param normal Unit world-space shading normal before the inside option.
     * @param distance Maximum probe length in world units.
     * @param settings Packed branch count and orientation and locality switches.
     * @return Unoccluded fraction, or one when sampling is unavailable.
     */
    [[nodiscard]] static float
    Evaluate(const void* context, glm::vec3 normal, float distance, unsigned settings) noexcept;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_OCCLUSION_H
