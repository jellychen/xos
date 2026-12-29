/**
 * @file wpe-scene-toplevel.h
 * @brief Represent a scene-backed WPE toplevel without a native window.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_TOPLEVEL_H
#define XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_TOPLEVEL_H

#if defined(NXR_UI_WPE)
#include "wpe-platform.h"

namespace XOS::UI::Detail {

/**
 * @brief Logical toplevel holding one WPE viewport.
 */
struct SceneWpeToplevel {
    /**
     * @brief Native base instance managed by GObject.
     */
    WPEToplevel parent_;
};

}  // namespace XOS::UI::Detail

#endif

#endif  // XOS_UI_BACKEND_PLATFORM_LINUX_WPE_SCENE_TOPLEVEL_H
