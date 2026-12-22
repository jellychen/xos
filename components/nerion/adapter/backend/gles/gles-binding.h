/**
 * @file gles-binding.h
 * @brief Selects how the GLES renderer obtains its EGL and GLES entry points.
 */

#ifndef NXR_ADAPTER_GLES_GLES_BINDING_H
#define NXR_ADAPTER_GLES_GLES_BINDING_H

namespace XOS::Nerion {

/**
 * @brief Choose a matched, runtime-loaded pair or the EGL/GLES provider linked by the host.
 */
enum class GlesBinding {
    /**
     * @brief Prefer the linked provider when available, unless a runtime directory is supplied.
     */
    AUTOMATIC,

    /**
     * @brief Open both driver libraries at runtime.
     */
    DYNAMIC,

    /**
     * @brief Use the provider selected by the build's link configuration.
     */
    LINKED,
};

/** Select the ANGLE translation backend when Nerion owns the EGL context. */
enum class AngleBackend {
    AUTOMATIC,
    D3D11,
    D3D11_ON_12,
    VULKAN,
    OPENGL,
    OPENGL_ES,
    METAL,
};

}  // namespace XOS::Nerion
#endif
