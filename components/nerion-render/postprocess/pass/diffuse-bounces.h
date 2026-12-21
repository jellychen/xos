/**
 * @file diffuse-bounces.h
 * @brief Computes view-independent diffuse radiance for a bounded set of opaque triangles.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_DIFFUSE_BOUNCES_H
#define NXR_RENDER_POSTPROCESS_PASS_DIFFUSE_BOUNCES_H

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief One oriented triangle with constant Lambertian reflectance.
 */
struct DiffusePatch {
    /**
     * @brief World-space corners, wound toward the receiving and reflecting hemisphere.
     */
    std::array<glm::vec3, 3> corners_;

    /**
     * @brief Unit face normal derived from the oriented corners.
     */
    glm::vec3 normal_;

    /**
     * @brief Linear RGB reflectance, clamped to the passive range [0, 1].
     */
    glm::vec3 reflectance_;
};

/**
 * @brief Integrate a triangle's projected solid angle above the receiver's tangent plane.
 * @param corners Source vertices relative to the receiving point.
 * @param normal Unit receiver normal.
 * @return Cosine-weighted solid angle divided by pi.
 */
[[nodiscard]] float DiffuseFormFactor(
    const std::array<glm::vec3, 3>& corners,
    const glm::vec3&                normal) noexcept;

/**
 * @brief Append reflected radiance to the authored emitter records used by the frame.
 * @param emitters Authored records, four vec4 values per triangle. Reflections are appended.
 * @param patches Bounded set of oriented surfaces, one additional emitter at most per patch.
 * @param nodes Stackless visibility hierarchy using pairs of bounding corners and offsets.
 * @param occluders World-space blocker corners, three vec4 values per triangle.
 * @param radius World-space transport radius for each leg.
 * @param bounces Maximum path length in diffuse reflections, including the final GPU gather.
 * @param patchBudget Maximum number of relays to encode after spatial refinement.
 */
void AppendDiffuseBounces(
    std::vector<glm::vec4>&       emitters,
    std::span<const DiffusePatch> patches,
    std::span<const glm::vec4>    nodes,
    std::span<const glm::vec4>    occluders,
    float                         radius,
    unsigned                      bounces,
    std::size_t                   patchBudget);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_POSTPROCESS_PASS_DIFFUSE_BOUNCES_H
