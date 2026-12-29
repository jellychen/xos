/**
 * @file wpe-scene-display.h
 * @brief Own the WPE device used to negotiate DMA buffer formats.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_DISPLAY_H
#define XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_DISPLAY_H

#if defined(NXR_UI_WPE)
#include "wpe-platform.h"

namespace XOS::UI::Detail {

/**
 * @brief Browser display with format negotiation for the Skia GPU.
 */
struct SceneWpeDisplay {
    /**
     * @brief Native base instance managed by GObject.
     */
    WPEDisplay parent_;

    /**
     * @brief Borrowed EGL display used only to query import capabilities.
     */
    EGLDisplay graphics_;

    /**
     * @brief Owned WPE description of the EGL renderer's DRM device.
     */
    WPEDRMDevice* device_;
};

}  // namespace XOS::UI::Detail

#endif

#endif  // XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_DISPLAY_H
