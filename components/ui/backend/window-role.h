/**
 * @file window-role.h
 * @brief Defines how the desktop should list a window.
 */

#ifndef NXR_UI_BACKEND_WINDOW_ROLE_H
#define NXR_UI_BACKEND_WINDOW_ROLE_H

namespace XOS::UI {

/**
 * @brief Desktop role selected before the platform window is created.
 */
enum class WindowRole {
    /**
     * @brief Independent application window with normal desktop shell behavior.
     */
    NORMAL,

    /**
     * @brief Auxiliary surface excluded from window lists where supported.
     */
    TOOL
};

}

#endif
