/**
 * @file backend-kind.h
 * @brief Identifies a native desktop window system.
 */

#ifndef NXR_UI_BACKEND_BACKEND_KIND_H
#define NXR_UI_BACKEND_BACKEND_KIND_H

namespace XOS::UI {

/**
 * @brief Selects or reports the application's native window system.
 */
enum class BackendKind {
    /**
     * @brief Select the host backend, preferring Wayland in a Wayland session.
     */
    AUTOMATIC,

    /**
     * @brief Use AppKit on macOS.
     */
    APPKIT,

    /**
     * @brief Use Win32 on Windows.
     */
    WINDOWS,

#pragma push_macro("WIN32")
#undef WIN32
    /**
     * @brief Compatibility name for the Win32 backend.
     */
    WIN32 = WINDOWS,
#pragma pop_macro("WIN32")
    /**
     * @brief Use XCB to connect to an X11 server on Linux.
     */
    X11,

    /**
     * @brief Use the Wayland compositor directly on Linux.
     */
    WAYLAND,
};

}

#endif
