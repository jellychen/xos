/**
 * @file shader-sources.h
 * @brief Native code for one stage of a fullscreen shader.
 */

#ifndef NXR_POSTPROCESS_SHADER_SOURCES_H
#define NXR_POSTPROCESS_SHADER_SOURCES_H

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
};

}  // namespace XOS::Nerion
#endif
