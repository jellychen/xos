/**
 * @file backend.h
 * @brief Native graphics selection for an offscreen canvas.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_BACKEND_H
#define XOS_PICASSO_XPU_BACKEND_BACKEND_H

namespace XOS::Picasso::Xpu {

/**
 * @brief Selects a graphics API without silently switching to CPU rasterization.
 */
enum class Backend {
    /**
     * @brief Select the first compiled, self-initializing API before opening a device.
     * @details Priority is Metal, D3D12, Vulkan and linked GLES. Driver errors propagate
     * to the caller without opening a different API.
     */
    AUTOMATIC,

    /**
     * @brief OpenGL ES with a current host context.
     */
    GLES,

    /**
     * @brief Vulkan graphics queue.
     */
    VULKAN,

    /**
     * @brief Apple Metal command queue.
     */
    METAL,

    /**
     * @brief Direct3D 12 direct queue.
     */
    D3D12,
};

}

#endif
