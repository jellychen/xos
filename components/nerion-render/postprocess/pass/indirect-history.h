/**
 * @file indirect-history.h
 * @brief Owns the diffuse radiance and reprojection metadata retained for one SceneView.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_INDIRECT_HISTORY_H
#define NXR_RENDER_POSTPROCESS_PASS_INDIRECT_HISTORY_H

#include "../../adapter/frame-target.h"
#include "../../core/matrix.h"
#include "../screen-space-indirect-light-options.h"
#include "environment-state.h"

#include <glm/vec3.hpp>
#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::Nerion {

class SceneView;

namespace Detail {

struct DrawPass;
struct Frame;
class EmissiveLighting;

/**
 * @brief Publish irradiance and geometry guidance together after a successful submission.
 */
struct IndirectHistory {
    /**
     * @brief Read-only radiance and depth/normal guides, plus the alternate writable atlas.
     */
    FrameTarget atlas_;
    FrameTarget spare_;

    /**
     * @brief Projection and world-space camera position used to record the atlas.
     */
    Matrix    projection_{1};
    glm::vec3 eye_{};

    /**
     * @brief Angular stratum of the last accepted static-camera gather, in sixty-fourths of a turn.
     */
    unsigned sample_phase_{};

    /**
     * @brief Source scene and visible layers whose opaque surfaces produced the history.
     */
    std::uint64_t scene_id_{};
    std::uint32_t layers_{};

    /**
     * @brief Illumination used to generate the incident diffuse radiance.
     */
    EnvironmentState environment_;

    /**
     * @brief Diffuse ray and geometry settings that must match before reusing the atlas.
     */
    ScreenSpaceIndirectLightOptions options_{};

    /**
     * @brief Full-resolution extent used to locate the centers of the reduced samples.
     */
    PixelSize extent_{};

    /**
     * @brief Immutable world-space light and visibility inputs used to produce this history.
     */
    std::shared_ptr<const EmissiveLighting> emitters_;
};

/**
 * @brief Plan diffuse history writes while preserving the previously accepted atlas.
 * @param frame Submission owning native attachment indices and the camera block.
 * @param draw Single-sample scene draw with configured diffuse lighting.
 * @param view Scene and camera identity that own this history.
 * @param previous History retained by the same View, or empty on its first update.
 * @return Staged history to publish only when the device accepts the submission.
 */
[[nodiscard]] IndirectHistory AppendIndirectHistory(
    Frame&                                frame,
    DrawPass&                             draw,
    const SceneView&                      view,
    const std::optional<IndirectHistory>& previous);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
