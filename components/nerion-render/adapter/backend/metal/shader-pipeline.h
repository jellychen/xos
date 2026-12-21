/**
 * @file shader-pipeline.h
 * @brief Metal functions and color-format PSOs for a custom fullscreen shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_PIPELINE_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_PIPELINE_H

#import <Metal/Metal.h>

#include <array>
#include <memory>

namespace XOS::Nerion {
class FullscreenShader;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Retain native stages for later creation of either color-format pipeline.
 */
struct MetalShaderPipeline {
    /**
     * @brief Retire this entry after its immutable program is no longer owned by the application.
     */
    std::weak_ptr<const FullscreenShader> owner_;

    /**
     * @brief Cached vertex and fragment functions for both attachment formats.
     */
    id<MTLFunction> vertex_{};
    id<MTLFunction> fragment_{};

    /**
     * @brief Replacement pipelines indexed by whether the output stays in HDR.
     */
    std::array<id<MTLRenderPipelineState>, 2> pipeline_{};
};

}  // namespace XOS::Nerion::Detail
#endif
