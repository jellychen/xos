/**
 * @file x11-display-scale.h
 * @brief Tracks live Xft DPI from the X11 desktop resource database.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_X11_DISPLAY_SCALE_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_X11_DISPLAY_SCALE_H

#include <xcb/xcb.h>

namespace XOS::UI::Detail {

/**
 * @brief Reads the desktop DPI and handles updates on the same UI-thread connection.
 */
class X11DisplayScale final {
public:

    /**
     * @brief Subscribe to X resource changes and read the initial scale.
     * @param connection Borrowed XCB connection dedicated to the desktop event loop.
     * @param root Screen zero root window holding RESOURCE_MANAGER.
     */
    X11DisplayScale(xcb_connection_t* connection, xcb_window_t root);

    /**
     * @brief Process a root property event and update the cached scale.
     * @param window Window named in the native event.
     * @param atom Property named in the native event.
     * @return True when the effective scale changed.
     */
    [[nodiscard]] bool Update(xcb_window_t window, xcb_atom_t atom);

    /**
     * @brief Read the cached desktop scale.
     * @return Positive physical pixels per logical pixel.
     */
    [[nodiscard]] float Get() const noexcept {
        return scale_;
    }

private:

    /**
     * @brief Read the current Xft DPI through the native X resource parser.
     * @return Desktop scale, defaulting to one for missing or invalid resources.
     */
    [[nodiscard]] float Read() const;

    /**
     * @brief Borrowed connection used to select and query root properties.
     */
    xcb_connection_t* connection_;

    /**
     * @brief Screen zero root holding the shared resource database.
     */
    xcb_window_t root_;

    /**
     * @brief Most recent desktop scale accepted by the UI thread.
     */
    float scale_ = 1;
};

}

#endif
