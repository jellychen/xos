/**
 * @file shader-options.h
 * @brief Per-pass inputs consumed by an application-authored fullscreen shader.
 */

#ifndef NXR_RENDER_POSTPROCESS_SHADER_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SHADER_OPTIONS_H

#include <array>
#include <memory>

namespace XOS::Nerion {

class FullscreenShader;
class Texture;

/**
 * @brief Set uniform values and optional textures without rebuilding the cached program.
 */
struct ShaderOptions {
    /**
     * @brief Immutable program shared across effects or frames.
     */
    std::shared_ptr<const FullscreenShader> program_;

    /**
     * @brief Seven application vectors, placed after the automatic input-size vector.
     */
    std::array<std::array<float, 4>, 7> uniforms_{};

    /**
     * @brief Auxiliary textures at bindings one to three. Empty slots sample the primary image.
     */
    std::array<std::shared_ptr<const Texture>, 3> textures_{};
};

}  // namespace XOS::Nerion
#endif
