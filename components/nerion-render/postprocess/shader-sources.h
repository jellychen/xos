/**
 * @file shader-sources.h
 * @brief Native code for one stage of a fullscreen shader.
 */

#ifndef NXR_RENDER_POSTPROCESS_SHADER_SOURCES_H
#define NXR_RENDER_POSTPROCESS_SHADER_SOURCES_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Supply code for each backend on which this shader stage can run.
 */
struct ShaderSources {
    /**
     * @brief GLSL ES 3.00 source with a main entry point, beginning with its version directive.
     */
    std::string gles_;

    /**
     * @brief Metal source exporting NxrShaderFragment or NxrShaderVertex for this stage.
     */
    std::string metal_;

    /**
     * @brief Validated Vulkan 1.1 SPIR-V words with a main entry point.
     */
    std::vector<std::uint32_t> vulkan_;

    /**
     * @brief HLSL Shader Model 5.0 source exporting NxrShaderFragment or NxrShaderVertex.
     * @details Both stages read float4 nxrParams[8] at b0. With the default vertex stage,
     * declare float4 SV_Position followed by float2 TEXCOORD0 in the fragment input.
     * The fragment may sample t0 through t3 with matching samplers s0 through s3.
     */
    std::string d3d12_;
};

}  // namespace XOS::Nerion
#endif
