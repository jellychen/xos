/**
 * @file image-pass.h
 * @brief Backend-neutral fullscreen post-process operation.
 */

#ifndef NXR_RENDER_POSTPROCESS_IMAGE_PASS_H
#define NXR_RENDER_POSTPROCESS_IMAGE_PASS_H

#include "glitch-sample.h"
#include "../post-effect.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample a completed color image and write its processed image to another target.
 */
struct PostProcessPass {
    /**
     * @brief Source image in the frame's resource table.
     */
    unsigned source_;

    /**
     * @brief Destination image, which must differ from source.
     */
    unsigned target_;

    /**
     * @brief GPU effect evaluated over the whole destination extent.
     */
    PostEffect effect_;

    /**
     * @brief Secondary image for Bloom resolve or the previous Afterimage result.
     */
    std::optional<unsigned> overlay_{};

    /**
     * @brief Active glitch controls and the displacement image, when scheduled.
     */
    std::optional<GlitchSample> glitch_{};

    /**
     * @brief Projection and coverage snapshot for the cube texture stage.
     */
    std::optional<std::array<float, 8>> cube_{};

    /**
     * @brief Borrow the immutable sampled texture independent of frame attachment overlays.
     * @return Glitch displacement, overlay pixels, or an empty owner.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& EffectTexture() const noexcept {
        return glitch_ ? glitch_->displacement_ : effect_.OverlayTexture();
    }
};

}  // namespace XOS::Nerion::Detail
#endif
