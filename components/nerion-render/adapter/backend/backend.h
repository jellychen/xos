/**
 * @file backend.h
 * @brief Select a graphics API explicitly or allow the renderer to choose for the platform.
 */

#ifndef NXR_RENDER_BACKEND_H
#define NXR_RENDER_BACKEND_H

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
     * @brief Use GLES 3 on a system EGL, native iOS EAGL or ANGLE context.
     */
    GLES,

    /**
     * @brief Request the Vulkan backend.
     */
    VULKAN,

    /**
     * @brief Use a native Windows Direct3D 12 graphics queue.
     */
    D3D12,
};

}  // namespace XOS::Nerion
#endif
