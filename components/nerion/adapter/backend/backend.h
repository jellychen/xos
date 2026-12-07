/**
 * @file backend.h
 * @brief Select a graphics API explicitly or allow the renderer to choose for the platform.
 */

#ifndef NXR_BACKEND_H
#define NXR_BACKEND_H

namespace XOS::Nerion {

/**
 * @brief Select a graphics API explicitly or allow the renderer to choose for the platform.
 */
enum class Backend {
    /**
     * @brief Select the default backend available in this build.
     */
    AUTOMATIC,

    /**
     * @brief Use the native Apple Metal device.
     */
    METAL,

    /**
     * @brief Use an EGL OpenGL ES 3 context.
     */
    GLES,

    /**
     * @brief Request the Vulkan backend.
     */
    VULKAN,
};

}  // namespace XOS::Nerion
#endif
