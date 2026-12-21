/**
 * @file emissive-lighting.h
 * @brief Packs uniform emissive triangles and exact mesh occluders for world-space tracing.
 */

#ifndef NXR_RENDER_POSTPROCESS_EMISSIVE_LIGHTING_H
#define NXR_RENDER_POSTPROCESS_EMISSIVE_LIGHTING_H

#include "../../adapter/draw.h"
#include "../screen-space-indirect-light-options.h"

#include <array>
#include <span>
#include <vector>

namespace XOS::Nerion {
class Scene;
}

namespace XOS::Nerion::Detail {

class EmissiveLighting;
class WorldOccluderPartitions;
struct SceneLighting;
struct ShadowPlan;

/**
 * @brief Select which radiance records are available to the world reflection rays.
 */
struct WorldReflectionLighting {
    /**
     * @brief Include emissive and diffuse relay records in reflections.
     */
    bool include_emitters_{true};

    /**
     * @brief Borrow lighting for diffuse surface proxies, or null to omit those proxies.
     */
    const SceneLighting* lighting_{};

    /**
     * @brief Optional active shadow atlas used to rule out unsupported shadowed proxies.
     */
    const ShadowPlan* shadows_{};
};

/**
 * @brief Check whether the scene can supply world-space light without finding visible draws.
 * @param scene Source scene, including published mesh materials and its material override.
 * @return False only when the material scan can rule out every world-space emitter.
 */
[[nodiscard]] bool MayHaveWorldEmitters(const Scene& scene) noexcept;

/**
 * @brief Test whether two temporal updates use identical world lighting records.
 * @param previous World lighting retained by the previous frame, or null.
 * @param current World lighting captured for the current frame, or null.
 * @return True when no emitter or blocker bytes changed.
 */
[[nodiscard]] bool SameWorldLighting(
    const EmissiveLighting* previous,
    const EmissiveLighting* current) noexcept;

/**
 * @brief Compare only the diffuse radiance and visibility inputs for diffuse history reuse.
 * @param previous World lighting retained by the previous frame, or null.
 * @param current World lighting captured for the current frame, or null.
 * @return True when diffuse rays see the same records.
 */
[[nodiscard]] bool SameWorldDiffuseLighting(
    const EmissiveLighting* previous,
    const EmissiveLighting* current) noexcept;

/**
 * @brief Build a bounded world-space light and visibility list from the view's opaque draws.
 */
class EmissiveLighting final {
public:

    /**
     * @brief Collect eligible emitters, visibility geometry, and optional diffuse reflections.
     * @param opaque Consecutive opaque draws in scene submission order.
     * @param partitions Per-compositor cache for dense triangle ranges.
     * @param indirect Diffuse settings for this View, or null to build only authored emitters.
     * @param reflections Optional surface lighting and emitter selection for world reflections.
     */
    explicit EmissiveLighting(
        std::span<const Draw>                  opaque,
        WorldOccluderPartitions&               partitions,
        const ScreenSpaceIndirectLightOptions* indirect    = nullptr,
        const WorldReflectionLighting&         reflections = {});

    /**
     * @brief Mark the integrated sources and split rigid batches only at source boundaries.
     * @param opaque Mutable span of the same opaque packets passed to the constructor.
     */
    void MarkSources(std::span<Draw> opaque) const noexcept;

    /**
     * @brief Borrow the GPU records. An empty list enables the screen-only path.
     */
    [[nodiscard]] std::span<const glm::vec4> Packed() const noexcept {
        return packed_;
    }

    /**
     * @brief Return whether the record prefix contains diffuse GI sources.
     */
    [[nodiscard]] bool HasDiffuse() const noexcept {
        return !packed_.empty() && packed_.front().z > 0;
    }

    /**
     * @brief Return whether any world radiance records can be hit by reflection rays.
     */
    [[nodiscard]] bool HasReflections() const noexcept {
        return bounds_.front().w > 0;
    }

    /**
     * @brief Borrow the emitter bounds, with the minimum's W lane indicating a nonempty list.
     * @details The maximum's W lane is one for exclusively diffuse reflection proxies.
     * @return Minimum and maximum world corners for rejecting whole ray segments.
     */
    [[nodiscard]] const std::array<glm::vec4, 2>& Bounds() const noexcept {
        return bounds_;
    }

private:

    /**
     * @brief Sorted offsets of opaque draws actually integrated as world-space sources.
     */
    std::vector<std::size_t> emitter_draws_;

    /**
     * @brief Counts, emissive and reflection-only triangles, visibility nodes and blocker
     * triangles.
     * @details Header lanes are total radiance count, visibility node count, diffuse count,
     * and the first triangle index used by specular reflection. A negative first
     * vertex W marks a reflection-only triangle whose three remaining W values
     * contain the independently lit reverse face in linear RGB.
     */
    std::vector<glm::vec4> packed_;

    /**
     * @brief Enclosing box of the triangles read by specular reflections.
     */
    std::array<glm::vec4, 2> bounds_{};
};

}  // namespace XOS::Nerion::Detail
#endif
