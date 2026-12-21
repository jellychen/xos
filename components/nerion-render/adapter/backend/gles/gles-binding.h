/**
 * @file gles-binding.h
 * @brief Selects how the GLES renderer obtains its EGL and GLES entry points.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_GLES_BINDING_H
#define NXR_RENDER_ADAPTER_GLES_GLES_BINDING_H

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

}  // namespace XOS::Nerion
#endif
