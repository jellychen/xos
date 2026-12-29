/**
 * @file win32-gpu-backend.h
 * @brief Selects the Skia presentation API for a Win32 window.
 */

#ifndef XOS_UI_BACKEND_WIN32_GPU_BACKEND_H
#define XOS_UI_BACKEND_WIN32_GPU_BACKEND_H

namespace XOS::UI {

/**
 * @brief Hardware candidates in automatic fallback order.
 */
enum class Win32GpuBackend {
    /**
     * @brief GLES through ANGLE on Vulkan.
     */
    ANGLE_VULKAN,

    /**
     * @brief GLES through ANGLE on Direct3D 11.
     */
    ANGLE_D3D,

    /**
     * @brief Native Vulkan swap chain.
     */
    VULKAN,

    /**
     * @brief Native Direct3D 12 swap chain.
     */
    D3D,

    /**
     * @brief Raster presentation or an exhausted candidate list.
     */
    NONE
};

}

#endif
