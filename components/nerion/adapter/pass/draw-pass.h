/**
 * @file draw-pass.h
 * @brief Render one ordered range of scene draws into a target.
 */

#ifndef NXR_ADAPTER_DRAW_PASS_H
#define NXR_ADAPTER_DRAW_PASS_H

#include "../pixel-rect.h"
#include "../../postprocess/pass/screen-lighting.h"
#include "../shadow-plan.h"
#include "../../core/color.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <glm/vec2.hpp>

namespace XOS::Nerion {
class Texture;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Render one ordered range of scene draws into a target.
 */
struct DrawPass {
    /**
     * @brief Destination index in the frame target list.
     */
    unsigned target_;

    /**
     * @brief Target-local scissor for every draw in the range.
     */
    PixelRect clip_;

    /**
     * @brief First draw index in the frame's shared draw list.
     */
    std::size_t first_;

    /**
     * @brief Draw count for the pass.
     */
    std::size_t count_;

    /**
     * @brief Index of the shared lighting for this scene view.
     */
    std::size_t lighting_;

    /**
     * @brief Environment atlas for the PBR draws in this view.
     */
    std::shared_ptr<const Texture> environment_;

    /**
     * @brief Absolute index after opaque draws where the view's refraction source is captured.
     */
    std::optional<std::size_t> transmission_start_;

    /**
     * @brief Optional specular and diffuse screen traces over the opaque prefix.
     */
    std::optional<ScreenSpaceLightingPass> screen_lighting_;

    /**
     * @brief Borrow the frame's invariant light-space shadow plan across camera samples.
     */
    const ShadowPlan* shadows_{};

    /**
     * @brief Physical pixels per logical unit, and View height in logical units for point size.
     */
    float pixel_ratio_{1};
    float logical_height_{};

    /**
     * @brief Straight linear color used to clear all raster samples before drawing.
     */
    Color clear_color_{};

    /**
     * @brief Subpixel camera shift in normalized device coordinates.
     */
    glm::vec2 clip_shift_{};

    /**
     * @brief Allow native placement storage to be shared across repeated reads of this draw range.
     */
    bool reuse_sample_instances_{};

    /**
     * @brief Allow this beauty pass to prepare a backdrop containing transmissive back faces.
     */
    bool transmission_backfaces_enabled_{};

    /**
     * @brief Capture only eligible back faces after the opaque range in this auxiliary pass.
     */
    bool transmission_backfaces_only_{};

    /**
     * @brief Resolved auxiliary scene color used instead of this draw's own opaque color.
     */
    std::optional<unsigned> transmission_source_{};

    /**
     * @brief Published GPU prefiltered environment index used in place of an uploaded atlas.
     */
    std::optional<unsigned> environment_target_{};

    /**
     * @brief Resolve the material cube override before the view's captured environment.
     * @param materialTarget Renderer-local raw cube referenced by the material.
     * @param uploadedCube Whether this material overrides the view with an uploaded cube.
     * @return Render target index to bind, or no index for the uploaded texture path.
     */
    [[nodiscard]] std::optional<unsigned> SampledEnvironment(
        std::optional<unsigned> materialTarget, bool uploadedCube) const noexcept {
        return materialTarget ? materialTarget : uploadedCube ? std::nullopt : environment_target_;
    }

    /**
     * @brief Find the shared boundary for opaque raster and the later forward range.
     * @return Absolute draw-list offset. An unsplit pass returns its end.
     */
    [[nodiscard]] std::size_t OpaqueEnd() const noexcept {
        return screen_lighting_ ? screen_lighting_->opaque_end_
                                : transmission_start_.value_or(first_ + count_);
    }

    /**
     * @brief Check whether transmission can sample this pass's clear color at every coordinate.
     * @return True when no opaque geometry, screen lighting or separate capture can modify it.
     */
    [[nodiscard]] bool HasUniformTransmissionBackdrop() const noexcept {
        return transmission_start_ && *transmission_start_ == first_ && !screen_lighting_ &&
               !transmission_source_;
    }

    /**
     * @brief Check whether only back faces are eligible at this location in the auxiliary raster.
     * @param index Absolute index in the submission's draw list.
     * @return True in the captured transmission range after opaque depth has been written.
     */
    [[nodiscard]] bool CapturesBackfacesAt(std::size_t index) const noexcept {
        return transmission_backfaces_only_ && transmission_start_ && index >= *transmission_start_;
    }
};

}  // namespace XOS::Nerion::Detail
#endif
