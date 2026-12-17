/**
 * @file x11-connection.h
 * @brief Owns an XCB connection and routes native window events.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_X11_CONNECTION_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_X11_CONNECTION_H

#include "x11-display-scale.h"

#include "platform/backend/desktop-backend.h"
#include "platform/backend/linux/desktop-egl-displays.h"
#include "platform/backend/linux/linux-appearance.h"

#include <EGL/egl.h>
#include <xcb/xcb.h>
#include <X11/Xlib.h>

#include <map>
#include <string_view>

namespace XOS::UI::Detail {

class X11Window;
class X11Clipboard;
class X11PointerInput;

/**
 * @brief Owns one X11 connection and its cached RandR monitor geometry.
 */
class X11Connection final : public DesktopBackend {
public:

    /**
     * @brief Adopt the XCB connection and configure optional extensions.
     * @param display Open Xlib display owned by this runtime.
     * @param connection Borrowed XCB segment of the same Xlib connection.
     * @param screen Native screen on this connection, valid until disconnect.
     */
    X11Connection(Display* display, xcb_connection_t* connection, xcb_screen_t* screen);

    /**
     * @brief Disconnect after all windows have closed.
     */
    ~X11Connection() override;

    /**
     * @brief Return the selected native implementation.
     * @return X11 backend identifier.
     */
    [[nodiscard]] BackendKind GetKind() const noexcept override;

    /**
     * @brief Copy the last reported RandR display modes.
     * @return Current cached monitor snapshots.
     */
    [[nodiscard]] std::vector<Screen> GetScreens() const override;

    /**
     * @brief Find the current output containing a point in root-window pixels.
     * @param x Horizontal coordinate in root-window pixels.
     * @param y Vertical coordinate in root-window pixels.
     * @return Borrowed current output, valid until display reconfiguration, or null.
     */
    [[nodiscard]] const Screen* FindOutput(float x, float y) const noexcept;

    /**
     * @brief Describe the monitor containing the window center.
     * @param window Native X11 window ID.
     * @param width Window width in pixels.
     * @param height Window height in pixels.
     * @return Borrowed output valid until display reconfiguration, or null when unknown.
     */
    [[nodiscard]] const Screen* GetWindowOutput(
        xcb_window_t window, int width, int height) const noexcept;

    /**
     * @brief Intern an X11 property or protocol atom.
     * @param name NUL-terminated atom name.
     * @return Atom ID or XCB_ATOM_NONE on connection failure.
     */
    [[nodiscard]] xcb_atom_t GetAtom(const char* name) const noexcept;

    /**
     * @brief Create and register an X11 window.
     * @param options Initial window properties.
     * @return Shared window, or null if XCB cannot create it.
     */
    [[nodiscard]] std::shared_ptr<Window> OpenWindow(const WindowOptions& options) override;

    /**
     * @brief Remove a window before destroying its XID.
     * @param window Native X11 window ID.
     */
    void Unregister(xcb_window_t window) noexcept;

    /**
     * @brief Dispatch X11 and Present events around a poll of the XCB socket.
     * @param timeout Maximum idle wait.
     * @return False when the X server disconnects.
     */
    [[nodiscard]] bool Pump(std::chrono::milliseconds timeout) override;

    /**
     * @brief Owned Xlib display, which also owns the XCB transport.
     */
    Display* display_ = nullptr;

    /**
     * @brief Optional XIM server connection owned by this display.
     */
    XIM input_method_ = nullptr;

    /**
     * @brief Selected XIM preedit and status style.
     */
    XIMStyle input_style_ = 0;

    /**
     * @brief Borrowed XCB transport used for RandR, Present and raster requests.
     */
    xcb_connection_t* connection_ = nullptr;

    /**
     * @brief Default screen description borrowed from the XCB setup data.
     */
    xcb_screen_t* screen_ = nullptr;

    /**
     * @brief Read the current desktop-wide logical-pixel scale.
     * @return Physical pixels per logical pixel.
     */
    [[nodiscard]] float GetScale() const noexcept {
        return display_scale_.Get();
    }

    /**
     * @brief True when X11 Present completion events can be subscribed.
     */
    bool has_present_ = false;

    /** @brief The server negotiated SYNC counters for window-manager resize requests. */
    bool has_sync_ = false;

    /**
     * @brief Access the clipboard owned by this connection.
     * @return Borrowed ICCCM selection adapter.
     */
    [[nodiscard]] X11Clipboard& Clipboard() noexcept;

    /**
     * @brief Select the precise native pointer stream on an owned window.
     * @param window Newly created native XID.
     * @return True if XI2 replaces the core pointer stream on this window.
     */
    [[nodiscard]] bool SelectPointerInput(xcb_window_t window);

    /**
     * @brief Lazily initialize EGL on the X11 display used by these native windows.
     * @param angle True for the ANGLE provider.
     * @return Borrowed EGL display and its driver, or an empty display when unsupported.
     */
    [[nodiscard]] EglDisplay GetEglDisplay(bool angle);

private:

    friend class X11PointerInput;

    /**
     * @brief Resolve and retain a native window across one input callback.
     * @param window Native target XID.
     * @return Live registered window or empty.
     */
    [[nodiscard]] std::shared_ptr<X11Window> FindWindow(xcb_window_t window) const;

    /**
     * @brief Refresh RandR monitor modes and update attached window metrics.
     */
    void RefreshScreens();

    /**
     * @brief Refresh the desktop DPI after a RESOURCE_MANAGER property notification.
     */
    void UpdateScale();

    /**
     * @brief Decode an ordinary XCB event and dispatch it to its native window.
     * @param event Borrowed XCB event.
     */
    void Dispatch(XEvent& event);

    /**
     * @brief Root resource subscription and cached desktop pixel ratio.
     */
    X11DisplayScale display_scale_;

    /** @brief Stable protocol IDs for this display, keyed by static protocol names. */
    std::map<std::string_view, xcb_atom_t> atoms_;

    /**
     * @brief One clipboard selection owner and transfer adapter for the X11 session.
     */
    std::unique_ptr<X11Clipboard> clipboard_;

    /**
     * @brief XI2 selection and device baselines for this display connection.
     */
    std::unique_ptr<X11PointerInput> pointer_input_;

    /**
     * @brief EGL window-system displays retired before the owned Xlib connection.
     */
    DesktopEglDisplays egl_displays_;

    /**
     * @brief Weak window references resolved by XID before delivering a native event.
     */
    std::map<xcb_window_t, std::weak_ptr<X11Window>> windows_;

    /**
     * @brief Effective desktop preferences shared by the toplevel windows.
     */
    LinuxAppearance appearance_;

    /**
     * @brief Cached native monitor geometry and modes.
     */
    std::vector<Screen> screens_;

    /**
     * @brief First RandR event code, or minus one when unavailable.
     */
    int randr_event_base_ = -1;
};

}

#endif
