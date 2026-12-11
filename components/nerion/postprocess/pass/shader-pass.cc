/**
 * @file shader-pass.cc
 * @brief Pack custom shader inputs in the common graphics layout.
 */

#include "shader-pass.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Prepend raster dimensions and reciprocal texel size to application vectors.
 * @param input Physical extent of the image read by the shader.
 * @return Packed uniforms in backend-independent order.
 */
std::array<float, 32> ShaderPass::Controls(PixelSize input) const noexcept {
    const float           width  = static_cast<float>(input.width_);
    const float           height = static_cast<float>(input.height_);
    std::array<float, 32> result{width, height, 1.0f / width, 1.0f / height};
    auto                  output = result.begin() + 4;
    for (const auto& vector : options_->uniforms_) {
        // Keep vector alignment identical to a GLSL std430 or Metal constant array.
        output = std::ranges::copy(vector, output).out;
    }
    if (tone_mapping_exposure_) {
        // Do not mutate shared application uniforms when the output exposure changes.
        result.back() = *tone_mapping_exposure_;
    }
    return result;
}

}  // namespace XOS::Nerion::Detail
