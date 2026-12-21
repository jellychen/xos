/**
 * @file reflection-history.h
 * @brief Retains the last accepted screen reflection and its projection on one renderer.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_REFLECTION_HISTORY_H
#define NXR_RENDER_POSTPROCESS_PASS_REFLECTION_HISTORY_H

#include "../../adapter/frame-target.h"
#include "../../core/matrix.h"
#include "../screen-space-reflection-options.h"
#include "environment-state.h"

#include <glm/vec3.hpp>
#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::Nerion {
class SceneView;

namespace Detail {
class EmissiveLighting;
struct DrawPass;
struct Frame;

/**
 * @brief A published reflection correction atlas and the alternate image for the next update.
 */
struct ReflectionHistory {
    /**
     * @brief Sampleable previous correction and guide atlas, and its spare attachment.
     */
    FrameTarget atlas_, spare_;

    /**
     * @brief World projection and eye used when rendering the published reflection.
     */
    Matrix    projection_{1};
    glm::vec3 eye_{};

    /**
     * @brief Rough reflection sample phase published with the atlas.
     */
    unsigned sample_phase_{};

    /**
     * @brief World identity and visibility mask used to select compatible history.
     */
    std::uint64_t scene_id_{};
    std::uint32_t layers_{};

    /**
     * @brief Probe orientation and radiance used by the signed reflection correction.
     */
    EnvironmentState environment_;

    /**
     * @brief Opaque raster extent and reflection parameters of the published update.
     */
    PixelSize                    extent_{};
    ScreenSpaceReflectionOptions options_{};

    /**
     * @brief World emitters and blockers seen by the last accepted specular trace.
     */
    std::shared_ptr<const EmissiveLighting> emitters_;
};

/**
 * @brief Stage a compatible read-only history and a distinct writable atlas.
 * @param frame Submission owning all native targets.
 * @param draw Single-sample opaque scene with reflections enabled.
 * @param view Source scene and camera visibility mask.
 * @param previous Last history owned by this View and renderer.
 * @return Atlas metadata to publish on success, or empty for spatial-only reconstruction.
 */
[[nodiscard]] std::optional<ReflectionHistory> AppendReflectionHistory(
    Frame&                                  frame,
    DrawPass&                               draw,
    const SceneView&                        view,
    const std::optional<ReflectionHistory>& previous);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
