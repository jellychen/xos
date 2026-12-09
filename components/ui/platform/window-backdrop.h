/**
 * @file window-backdrop.h
 * @brief Selects a native desktop window background material by its intended use.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_BACKDROP_H
#define NXR_UI_PLATFORM_WINDOW_BACKDROP_H

namespace XOS::UI {

/**
 * @brief Requests a system material, allowing the desktop to apply its own colors and effects.
 */
enum class WindowBackdrop {
    /**
     * @brief Use the ordinary client background.
     */
    NONE,
    /**
     * @brief Use the default material for a persistent window.
     */
    WINDOW,
    /**
     * @brief Use a sidebar material or the platform's alternative persistent material.
     */
    SIDEBAR,
    /**
     * @brief Use the platform's material for transient UI.
     */
    TRANSIENT,
    /**
     * @brief Use the material intended for a window with tabs when available.
     */
    TABBED,
};

}

#endif
