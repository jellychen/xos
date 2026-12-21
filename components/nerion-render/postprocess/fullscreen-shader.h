/**
 * @file fullscreen-shader.h
 * @brief Immutable program shared by custom image passes.
 */

#ifndef NXR_RENDER_POSTPROCESS_FULLSCREEN_SHADER_H
#define NXR_RENDER_POSTPROCESS_FULLSCREEN_SHADER_H

#include "shader-sources.h"

namespace XOS::Nerion {

/**
 * @brief Create once, then share across ShaderOptions to reuse each device's program and pipelines.
 * @details The default vertex emits a fullscreen triangle with top-down UVs. The optional vertex
 * receives three vertex IDs and the same numeric controls as the fragment stage.
 */
class FullscreenShader final {
public:

    /**
     * @brief Copy shader stages for later compilation on each selected backend.
     * @param fragment Native fragment code for one or more backends.
     * @param vertex Optional native replacement vertex, independently selectable per backend.
     * @throws std::invalid_argument If the fragment bundle is empty or code storage is malformed.
     */
    explicit FullscreenShader(const ShaderSources& fragment, const ShaderSources& vertex = {});

    /**
     * @brief Borrow the immutable fragment stage.
     * @return Native sources valid for this program's lifetime.
     */
    [[nodiscard]] const ShaderSources& Fragment() const noexcept {
        return fragment_;
    }

    /**
     * @brief Borrow the optional vertex stage.
     * @return Native sources. Empty backend entries select the engine's fullscreen triangle.
     */
    [[nodiscard]] const ShaderSources& Vertex() const noexcept {
        return vertex_;
    }

private:

    /**
     * @brief Immutable stage pair used as the native program cache identity.
     */
    const ShaderSources fragment_;
    const ShaderSources vertex_;
};

}  // namespace XOS::Nerion
#endif
