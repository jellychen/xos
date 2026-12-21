/**
 * @file color-controls.h
 * @brief Packs per-pass image controls for the shared color effects shader.
 */

#ifndef NXR_RENDER_POSTPROCESS_COLOR_CONTROLS_H
#define NXR_RENDER_POSTPROCESS_COLOR_CONTROLS_H

#include "image-pass.h"
#include "../../core/pixel-size.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Pack the color effect PSO's two float4 values.
 * @param pass Active image effect and its optional per-frame controls.
 * @param extent Source image dimensions for effects that work in pixels.
 * @return Mode and its seven shader inputs.
 */
[[nodiscard]] inline std::array<float, 8> ColorEffectControls(
    const PostProcessPass& pass,
    PixelSize              extent) noexcept {
    if (pass.cube_) {
        return *pass.cube_;
    }
    if (pass.glitch_) {
        // The shader reads the image size from the bound texture for glitch noise.
        const auto& controls = pass.glitch_->controls_;
        return {
            float(PostEffect::GLITCH),
            controls[0],
            controls[1],
            controls[2],
            controls[3],
            controls[4],
            controls[5],
            controls[6]};
    }
    const auto& effect = pass.effect_;
    return {
        static_cast<float>(effect.kind_),
        static_cast<float>(extent.width_),
        static_cast<float>(extent.height_),
        0,
        effect.parameters_[0],
        effect.parameters_[1],
        effect.parameters_[2],
        effect.parameters_[3]};
}

}  // namespace XOS::Nerion::Detail

#endif
