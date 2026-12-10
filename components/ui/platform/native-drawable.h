/**
 * @file native-drawable.h
 * @brief Borrowed native presentation objects for a window with an external GPU producer.
 */

#ifndef XOS_UI_PLATFORM_NATIVE_DRAWABLE_H
#define XOS_UI_PLATFORM_NATIVE_DRAWABLE_H
#include <cstdint>
#include <optional>
#include <utility>

namespace XOS::UI {
/**
 * @brief Native objects expire when the window is closed. Desktop coordinates use screen units.
 */
struct NativeDrawable {
    /**
     * @brief Native protocol of this window, independent of the active graphics API.
     */
    enum class Kind {
        /**
         * @brief No presentation target is available.
         */
        NONE,

        /**
         * @brief Borrow a CAMetalLayer from AppKit.
         */
        APPLE_LAYER,

        /**
         * @brief Borrow a Win32 window handle.
         */
        WINDOWS_HWND,

        /**
         * @brief Use the display connection, XID and matching native visual.
         */
        X11,

        /**
         * @brief Use the display connection and the window's wl_surface.
         */
        WAYLAND
    };

    /**
     * @brief Identifies the representation of handle_ and display_.
     */
    Kind kind_ = Kind::NONE;

    /**
     * @brief CAMetalLayer, HWND or wl_surface.
     */
    void* handle_ = nullptr;

    /**
     * @brief Borrowed Linux display connection.
     */
    void* display_ = nullptr;

    /**
     * @brief X11 Window XID.
     */
    unsigned long xid_ = 0;

    /**
     * @brief Visual of the X drawable for choosing an EGL window configuration.
     */
    unsigned long visual_id_ = 0;

    /**
     * @brief ID matching the current output returned by Application::GetScreens.
     */
    std::uint64_t screen_id_ = 0;

    /**
     * @brief Top-left desktop location if reported by this window system.
     */
    std::optional<std::pair<int, int>> position_;
};
}

#endif
