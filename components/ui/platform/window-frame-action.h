/**
 * @file window-frame-action.h
 * @brief Identifies native operations for custom window-frame controls.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_FRAME_ACTION_H
#define NXR_UI_PLATFORM_WINDOW_FRAME_ACTION_H

namespace XOS::UI {

/**
 * @brief Native window operation exposed to user-drawn caption buttons.
 */
enum class WindowFrameAction {
    /**
     * @brief Ask the application to close the window.
     */
    CLOSE,
    /**
     * @brief Ask the system to iconify the window.
     */
    MINIMIZE,
    /**
     * @brief Ask the system to maximize the window.
     */
    MAXIMIZE,
    /**
     * @brief Recover a minimized window or return a maximized window to its normal size.
     */
    RESTORE,
    /**
     * @brief Ask the window manager to raise this window once.
     */
    BRING_TO_TOP,
};

}

#endif
