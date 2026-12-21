/**
 * @file shader-pass.h
 * @brief Recorded fullscreen evaluation of a custom program.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_SHADER_PASS_H
#define NXR_RENDER_POSTPROCESS_PASS_SHADER_PASS_H

#include "../../core/pixel-size.h"
#include "../shader-options.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Run the authored shader once into a cleared color attachment.
 */
struct ShaderPass {
    /**
     * @brief Completed stack input and distinct output attachment indices.
     */
    unsigned source_;
    unsigned target_;

    /**
     * @brief Own the program, numbers and textures until the graph consumes this pass.
     */
    std::shared_ptr<const ShaderOptions> options_;

    /**
     * @brief Replace the last uniform component with exposure only when executing an output curve.
     */
    std::optional<float> tone_mapping_exposure_{};

    /**
     * @brief Pack the input dimensions and all application values in shader register order.
     * @param input Nonempty extent of the primary image.
     * @return Eight float4 slots matching uniforms, push constants or Metal buffer zero.
     */
    [[nodiscard]] std::array<float, 32> Controls(PixelSize input) const noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
