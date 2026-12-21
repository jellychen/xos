/**
 * @file shader-program.h
 * @brief Cached GLES program for an authored fullscreen effect.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_PROGRAM_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_PROGRAM_H

#include "api.h"

#include <memory>

namespace XOS::Nerion {
class FullscreenShader;
}

namespace XOS::Nerion::Detail {

/**
 * @brief A linked program confined to its EGL context and retired when its owner expires.
 */
struct GlesShaderProgram {
    /**
     * @brief Application program identity without extending its lifetime.
     */
    std::weak_ptr<const FullscreenShader> owner_;

    /**
     * @brief Native program name and first uniform vector location.
     */
    GLuint name_{};
    GLint  controls_{-1};

    /**
     * @brief Linked auxiliary inputs. Optimized-out samplers require no fallback image.
     */
    unsigned auxiliary_mask_{};
};

}  // namespace XOS::Nerion::Detail
#endif
