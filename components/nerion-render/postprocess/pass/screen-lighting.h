/**
 * @file screen-lighting.h
 * @brief Describes a scene split for lighting computed from the opaque surfaces.
 */

#ifndef NXR_RENDER_POSTPROCESS_SCREEN_LIGHTING_H
#define NXR_RENDER_POSTPROCESS_SCREEN_LIGHTING_H

#include "../screen-space-indirect-light-options.h"
#include "../screen-space-ambient-occlusion-options.h"
#include "../screen-space-reflection-options.h"
#include "indirect-history-pass.h"
#include "reflection-history-pass.h"

#include <cstddef>
#include <memory>
#include <optional>

namespace XOS::Nerion::Detail {

class EmissiveLighting;

/**
 * @brief Apply screen lighting after opaque draws and before transmission and blending.
 */
struct ScreenSpaceLightingPass {
    /**
     * @brief First glass or blended draw, or one past the last opaque draw.
     */
    std::size_t opaque_end_;

    /**
     * @brief Camera near and far planes used to recover view-space depth.
     */
    float near_plane_, far_plane_;

    /**
     * @brief Optional opaque specular reflection controls for this view.
     */
    std::optional<ScreenSpaceReflectionOptions> reflections_;

    /**
     * @brief Optional opaque diffuse bounce controls for this view.
     */
    std::optional<ScreenSpaceIndirectLightOptions> indirect_;

    /**
     * @brief Optional contact occlusion controls for this view.
     */
    std::optional<ScreenSpaceAmbientOcclusionOptions> occlusion_;

    /**
     * @brief Immutable world-space light records shared by all samples of this View.
     */
    std::shared_ptr<const EmissiveLighting> emitters_{};

    /**
     * @brief Optional world geometry read by specular rays, shared with diffuse when enabled.
     */
    std::shared_ptr<const EmissiveLighting> reflection_emitters_{};

    /**
     * @brief Optional reduced-resolution history resolve for indirect irradiance.
     */
    std::optional<IndirectHistoryPass> history_{};

    /**
     * @brief Reduced or temporally accumulated specular correction, when requested by the View.
     */
    std::optional<ReflectionHistoryPass> reflection_history_{};
};

}  // namespace XOS::Nerion::Detail
#endif
