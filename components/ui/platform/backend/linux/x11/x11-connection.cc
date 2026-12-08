/**
 * @file x11-connection.cc
 * @brief Implements the XCB event pump and RandR display enumeration.
 */

#include "x11-connection.h"

#include "../event-poll.h"

#include "x11-clipboard.h"
#include "x11-pointer-input.h"
#include "x11-window.h"
#include "../backends.h"
// Xlib's Success macro collides with Common::Result::Success.
#undef Success
#include "common/thread/event-looper.h"

#include <EGL/eglext.h>
#include <xcb/present.h>
#include <X11/Xlib-xcb.h>
#include <X11/Xresource.h>
#include <xcb/randr.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <clocale>
#include <memory>
#include <poll.h>
#include <string_view>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Detect a root visual compatible with the shared raster format.
 * @param setup Native connection setup.
 * @param screen Default X11 screen.
 * @return True for little-endian XRGB/BGRA-compatible true-color visuals.
 */
bool SupportsRaster(const xcb_setup_t* setup, const xcb_screen_t* screen) {
    if (setup->image_byte_order != XCB_IMAGE_ORDER_LSB_FIRST) {
        return false;
    }
    bool hasFormat = false;
    for (auto format = xcb_setup_pixmap_formats_iterator(setup); format.rem;
         xcb_format_next(&format)) {
        hasFormat |= format.data->depth == screen->root_depth && format.data->bits_per_pixel == 32;
    }
    if (!hasFormat) {
        return false;
    }
    for (auto depth = xcb_screen_allowed_depths_iterator(screen); depth.rem;
         xcb_depth_next(&depth)) {
        for (auto visual = xcb_depth_visuals_iterator(depth.data); visual.rem;
             xcb_visualtype_next(&visual)) {
            if (visual.data->visual_id == screen->root_visual) {
                return visual.data->red_mask == 0x00ff0000 &&
                       visual.data->green_mask == 0x0000ff00 &&
                       visual.data->blue_mask == 0x000000ff;
            }
        }
    }
    return false;
}

/**
 * @brief Read the desktop's Xft.dpi resource into a logical pixel scale.
 * @param connection Borrowed X11 runtime.
 * @return Positive scale, defaulting to one.
 */
float ReadScale(const X11Connection& connection) {
    const auto resource = xcb_get_property(
        connection.connection_,
        false,
        RootWindow(connection.display_, 0),
        XCB_ATOM_RESOURCE_MANAGER,
        XCB_ATOM_STRING,
        0,
        32768);
    const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
        xcb_get_property_reply(connection.connection_, resource, nullptr), std::free);
    if (!reply || reply->type != XCB_ATOM_STRING || reply->format != 8) {
        return 1;
    }
    const std::string values(
        static_cast<const char*>(xcb_get_property_value(reply.get())),
        xcb_get_property_value_length(reply.get()));
    const std::unique_ptr<std::remove_pointer_t<XrmDatabase>, decltype(&XrmDestroyDatabase)>
        database(XrmGetStringDatabase(values.c_str()), XrmDestroyDatabase);
    XrmValue value{};
    char*    type = nullptr;
    if (!database || !XrmGetResource(database.get(), "Xft.dpi", "Xft.Dpi", &type, &value) ||
        !value.addr) {
        return 1;
    }
    char*      end = nullptr;
    const auto dpi = std::strtof(value.addr, &end);
    if (end) {
        end += std::strspn(end, " \t\r\n");
    }
    return end && !*end && dpi >= 48 && dpi <= 768 ? dpi / 96.f : 1.f;
}

/**
 * @brief Compute one RandR mode's vertical refresh rate.
 * @param mode RandR timing information.
 * @return Refresh rate in hertz, or zero for incomplete timing information.
 */
float GetModeRate(const xcb_randr_mode_info_t& mode) {
    if (!mode.htotal || !mode.vtotal) {
        return 0;
    }
    double rate = static_cast<double>(mode.dot_clock) / mode.htotal / mode.vtotal;
    if (mode.mode_flags & XCB_RANDR_MODE_FLAG_INTERLACE) {
        rate *= 2;
    }
    if (mode.mode_flags & XCB_RANDR_MODE_FLAG_DOUBLE_SCAN) {
        rate *= 0.5;
    }
    return static_cast<float>(rate);
}

}

/**
 * @brief Subscribe to native display changes and record available extensions.
 * @param display Owned Xlib display.
 * @param connection Borrowed XCB transport.
 * @param screen Borrowed setup screen.
 */
X11Connection::X11Connection(Display* display, xcb_connection_t* connection, xcb_screen_t* screen)
    : display_(display), connection_(connection), screen_(screen) {
    // RESOURCE_MANAGER is shared on screen zero and can change after all windows are mapped.
    constexpr std::uint32_t kResourceEvents = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(
        connection_, RootWindow(display_, 0), XCB_CW_EVENT_MASK, &kResourceEvents);
    XrmInitialize();
    scale_ = ReadScale(*this);
    XSetLocaleModifiers("");
    input_method_ = XOpenIM(display_, nullptr, nullptr, nullptr);
    if (input_method_) {
        XIMStyles* styles = nullptr;
        if (!XGetIMValues(input_method_, XNQueryInputStyle, &styles, nullptr) && styles) {
            // Prefer IME-owned positioned preedit, then the IME's default composition UI.
            constexpr XIMStyle kPreferred[]{
                XIMPreeditPosition | XIMStatusNothing,
                XIMPreeditNothing | XIMStatusNothing,
                XIMPreeditNone | XIMStatusNone};
            for (const auto candidate : kPreferred) {
                auto* end = styles->supported_styles + styles->count_styles;
                if (std::find(styles->supported_styles, end, candidate) != end) {
                    input_style_ = candidate;
                    break;
                }
            }
            XFree(styles);
        }
    }
    const auto* present = xcb_get_extension_data(connection_, &xcb_present_id);
    has_present_        = present && present->present;
    const auto* randr   = xcb_get_extension_data(connection_, &xcb_randr_id);
    if (randr && randr->present) {
        randr_event_base_ = randr->first_event;
        xcb_randr_select_input(
            connection_,
            screen_->root,
            XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE | XCB_RANDR_NOTIFY_MASK_CRTC_CHANGE |
                XCB_RANDR_NOTIFY_MASK_OUTPUT_CHANGE);
    }
    clipboard_ = std::make_unique<X11Clipboard>(*this);
    pointer_input_ = std::make_unique<X11PointerInput>(display_, screen_->root);
    RefreshScreens();
}

/**
 * @brief Close the XCB file descriptor and release its setup data.
 */
X11Connection::~X11Connection() {
    egl_displays_.Close();
    clipboard_.reset();
    if (input_method_) {
        XCloseIM(input_method_);
    }
    XCloseDisplay(display_);
}

/**
 * @brief Report this connection's display protocol.
 * @return X11 backend kind.
 */
BackendKind X11Connection::GetKind() const noexcept {
    return BackendKind::X11;
}

/**
 * @brief Return snapshots from the most recent RandR query.
 * @return Current X11 monitor descriptions.
 */
std::vector<Screen> X11Connection::GetScreens() const {
    return screens_;
}

/**
 * @brief Look up a cached RandR output without copying the screen list.
 * @param x Root-window pixel coordinate.
 * @param y Root-window pixel coordinate.
 * @return Borrowed containing output or null.
 */
const Screen* X11Connection::FindOutput(float x, float y) const noexcept {
    for (const auto& screen : screens_) {
        if (x >= screen.x_ && x < screen.x_ + screen.width_ && y >= screen.y_ &&
            y < screen.y_ + screen.height_) {
            return &screen;
        }
    }
    return nullptr;
}

/**
 * @brief Find the mode containing a native window's center.
 * @param window Native X11 drawable.
 * @param width Client width in pixels.
 * @param height Client height in pixels.
 * @return Borrowed monitor description, or null if unavailable.
 */
const Screen* X11Connection::GetWindowOutput(
    xcb_window_t window, int width, int height) const noexcept {
    if (screens_.empty()) {
        return nullptr;
    }
    if (screens_.size() == 1) {
        return &screens_.front();
    }
    const auto request =
        xcb_translate_coordinates(connection_, window, screen_->root, width / 2, height / 2);
    const std::unique_ptr<xcb_translate_coordinates_reply_t, decltype(&std::free)> reply(
        xcb_translate_coordinates_reply(connection_, request, nullptr), std::free);
    if (reply) {
        if (const auto* screen = FindOutput(reply->dst_x, reply->dst_y)) {
            return screen;
        }
    }
    return &screens_.front();
}

/**
 * @brief Intern an X11 property name on the live connection.
 * @param name NUL-terminated X11 atom name.
 * @return Atom or XCB_ATOM_NONE.
 */
xcb_atom_t X11Connection::GetAtom(const char* name) const noexcept {
    const auto request = xcb_intern_atom(connection_, false, std::strlen(name), name);
    const std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> reply(
        xcb_intern_atom_reply(connection_, request, nullptr), std::free);
    return reply ? reply->atom : static_cast<xcb_atom_t>(XCB_ATOM_NONE);
}

/**
 * @brief Register a new XID for event dispatch.
 * @param options Initial window properties.
 * @return New desktop window or null.
 */
std::shared_ptr<Window> X11Connection::OpenWindow(const WindowOptions& options) {
    auto window = std::make_shared<X11Window>(*this, options);
    if (!window->xid_) {
        return {};
    }
    windows_.emplace(window->xid_, window);
    return window;
}

/**
 * @brief Remove a native window before XCB can deliver stale events to it.
 * @param window Native XID.
 */
void X11Connection::Unregister(xcb_window_t window) noexcept {
    windows_.erase(window);
}

/**
 * @brief Share the X11 clipboard across every window in this connection.
 * @return Borrowed clipboard adapter.
 */
X11Clipboard& X11Connection::Clipboard() noexcept {
    return *clipboard_;
}

/**
 * @brief Subscribe the window before it can receive its first pointer event.
 * @param window Native XID just registered with the X server.
 * @return True if the connection selected XI2 input for it.
 */
bool X11Connection::SelectPointerInput(xcb_window_t window) {
    return pointer_input_->SelectWindow(window);
}

/**
 * @brief Open the X11 EGL platform on the same screen and lifetime as the XCB windows.
 * @param angle True for the ANGLE provider, false for linked EGL.
 * @return Initialized EGL display and its driver, or empty when unavailable.
 */
EglDisplay X11Connection::GetEglDisplay(bool angle) {
    return egl_displays_.Get(EGL_PLATFORM_X11_KHR, display_, angle, DefaultScreen(display_));
}

/**
 * @brief Dispatch a fair event batch, waiting only if nothing is already queued.
 * @param timeout Maximum idle wait.
 * @return False on connection loss.
 */
bool X11Connection::Pump(std::chrono::milliseconds timeout) {
    using XOS::Common::EventLooper;
    if (LinuxEventPoll::DispatchPending()) {
        timeout = std::chrono::milliseconds::zero();
    }
    if (auto* looper = EventLooper::Current(); looper && looper->DispatchHostEvents()) {
        timeout = std::chrono::milliseconds::zero();
    }
    clipboard_->Expire();
    xcb_flush(connection_);

    // Xlib owns ordinary events so XFilterEvent can deliver the XIM protocol. XCB's
    // special Present events remain separate and are drained after each ordinary batch.
    constexpr int kMaxEvents = 64;
    bool          hadWork    = false;
    for (int pass = 0; pass < 2; ++pass) {
        for (int index = 0; index < kMaxEvents && XPending(display_) > 0; ++index) {
            XEvent event{};
            XNextEvent(display_, &event);
            hadWork = true;
            if (!clipboard_->Dispatch(event) && !XFilterEvent(&event, None)) {
                Dispatch(event);
            }
        }
        // Merge exposures with the latest configure event before rendering each mapped window.
        // Paint can enter a nested pump, so resume by XID after callbacks.
        const auto last = windows_.empty() ? 0u : windows_.rbegin()->first;
        for (auto entry = windows_.begin(); entry != windows_.end() && entry->first <= last;) {
            const auto xid = entry->first;
            if (const auto window = entry->second.lock()) {
                window->DispatchPendingUpdates();
                for (int index = 0; index < kMaxEvents && window->DispatchPresent(); ++index) {
                    hadWork = true;
                }
            }
            entry = windows_.upper_bound(xid);
        }
        if (hadWork || pass == 1 || timeout.count() == 0 || xcb_connection_has_error(connection_)) {
            break;
        }
        auto* const           host = EventLooper::Current();
        std::array descriptors{
            pollfd{xcb_get_file_descriptor(connection_), POLLIN, 0},
            pollfd{host ? host->GetHostDescriptor() : -1, POLLIN, 0},
        };
        LinuxEventPoll wait(descriptors);
        wait.Wait(clipboard_->GetWait(timeout));
        if (descriptors[0].revents & (POLLHUP | POLLERR | POLLNVAL)) {
            return false;
        }
        wait.Dispatch();
        if (descriptors[1].revents & POLLIN) {
            if (auto* looper = EventLooper::Current();
                looper && looper->GetHostDescriptor() == descriptors[1].fd) {
                looper->DispatchHostEvents();
            }
        }
    }
    clipboard_->Expire();
    return !xcb_connection_has_error(connection_);
}

/**
 * @brief Refresh output names, rectangles and active display modes.
 */
void X11Connection::RefreshScreens() {
    screens_.clear();
    if (randr_event_base_ >= 0) {
        const auto request = xcb_randr_get_screen_resources_current(connection_, screen_->root);
        const std::unique_ptr<xcb_randr_get_screen_resources_current_reply_t, decltype(&std::free)>
            resources(
                xcb_randr_get_screen_resources_current_reply(connection_, request, nullptr),
                std::free);
        if (resources) {
            const auto* outputs = xcb_randr_get_screen_resources_current_outputs(resources.get());
            const auto* modes   = xcb_randr_get_screen_resources_current_modes(resources.get());
            const int   outputCount =
                xcb_randr_get_screen_resources_current_outputs_length(resources.get());
            const int modeCount =
                xcb_randr_get_screen_resources_current_modes_length(resources.get());
            for (int index = 0; index < outputCount; ++index) {
                const auto infoRequest = xcb_randr_get_output_info(
                    connection_, outputs[index], resources->config_timestamp);
                const std::unique_ptr<xcb_randr_get_output_info_reply_t, decltype(&std::free)> info(
                    xcb_randr_get_output_info_reply(connection_, infoRequest, nullptr), std::free);
                if (!info || !info->crtc || info->connection != XCB_RANDR_CONNECTION_CONNECTED) {
                    continue;
                }
                const auto crtcRequest =
                    xcb_randr_get_crtc_info(connection_, info->crtc, resources->config_timestamp);
                const std::unique_ptr<xcb_randr_get_crtc_info_reply_t, decltype(&std::free)> crtc(
                    xcb_randr_get_crtc_info_reply(connection_, crtcRequest, nullptr), std::free);
                if (!crtc || !crtc->mode) {
                    continue;
                }
                Screen screen;
                screen.id_ = outputs[index];
                screen.name_.assign(
                    reinterpret_cast<const char*>(xcb_randr_get_output_info_name(info.get())),
                    xcb_randr_get_output_info_name_length(info.get()));
                screen.x_      = crtc->x;
                screen.y_      = crtc->y;
                screen.width_  = crtc->width;
                screen.height_ = crtc->height;
                screen.scale_  = scale_;
                for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex) {
                    if (modes[modeIndex].id == crtc->mode) {
                        screen.refresh_hz_ = GetModeRate(modes[modeIndex]);
                        break;
                    }
                }
                screens_.push_back(std::move(screen));
            }
        }
    }
    if (screens_.empty()) {
        screens_.push_back(
            {screen_->root,
             "X11 screen",
             0,
             0,
             screen_->width_in_pixels,
             screen_->height_in_pixels,
             scale_,
             0});
    }
    for (const auto& [xid, entry] : windows_) {
        if (const auto window = entry.lock()) {
            window->UpdateRefresh(true);
            window->RequestFrame();
        }
    }
}

/**
 * @brief Resolve a native event to its registered window.
 * @param event Borrowed XCB event.
 */
void X11Connection::Dispatch(XEvent& event) {
    if (event.type == GenericEvent) {
        pointer_input_->Dispatch(event.xcookie, *this);
        return;
    }
    if (randr_event_base_ >= 0 &&
        (event.type == randr_event_base_ + XCB_RANDR_SCREEN_CHANGE_NOTIFY ||
         event.type == randr_event_base_ + XCB_RANDR_NOTIFY)) {
        RefreshScreens();
        return;
    }
    if (event.type == PropertyNotify && event.xproperty.window == RootWindow(display_, 0) &&
        event.xproperty.atom == XCB_ATOM_RESOURCE_MANAGER) {
        UpdateScale();
        return;
    }
    xcb_window_t xid = static_cast<xcb_window_t>(event.xany.window);
    switch (event.type) {
    case ConfigureNotify: xid = static_cast<xcb_window_t>(event.xconfigure.window); break;
    case MapNotify:       xid = static_cast<xcb_window_t>(event.xmap.window); break;
    case UnmapNotify:     xid = static_cast<xcb_window_t>(event.xunmap.window); break;
    case DestroyNotify:   xid = static_cast<xcb_window_t>(event.xdestroywindow.window); break;
    }
    if (const auto window = FindWindow(xid)) {
        window->Dispatch(event);
    }
}

/**
 * @brief Apply a desktop DPI change to screen snapshots and every live X11 window.
 */
void X11Connection::UpdateScale() {
    const auto scale = ReadScale(*this);
    if (scale == scale_) {
        return;
    }
    scale_ = scale;
    for (auto& screen : screens_) {
        screen.scale_ = scale;
    }
    for (const auto& [xid, entry] : windows_) {
        if (const auto window = entry.lock()) {
            window->UpdateScale(scale);
        }
    }
}

/**
 * @brief Retain the current registry entry, when it still owns the target XID.
 * @param window XID carried by the event.
 * @return Strong reference for dispatch, or empty when the window has disappeared.
 */
std::shared_ptr<X11Window> X11Connection::FindWindow(xcb_window_t window) const {
    const auto entry = windows_.find(window);
    return entry == windows_.end() ? nullptr : entry->second.lock();
}

/**
 * @brief Open the configured X11 display and check for a compatible raster visual.
 * @return X11 connection, or null when the display or visual is unavailable.
 */
std::unique_ptr<DesktopBackend> CreateX11Backend() {
    // XIM uses LC_CTYPE. Respect an application-selected locale when it is already set.
    const auto* current = std::setlocale(LC_CTYPE, nullptr);
    if (current && std::string_view(current) == "C") {
        std::setlocale(LC_CTYPE, "");
    }
    std::unique_ptr<Display, decltype(&XCloseDisplay)> display(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!display) {
        return {};
    }
    auto* connection = XGetXCBConnection(display.get());
    if (!connection || xcb_connection_has_error(connection)) {
        return {};
    }
    const auto* setup  = xcb_get_setup(connection);
    int         index  = DefaultScreen(display.get());
    auto        screen = xcb_setup_roots_iterator(setup);
    while (screen.rem && index-- > 0) {
        xcb_screen_next(&screen);
    }
    if (!screen.rem || !SupportsRaster(setup, screen.data)) {
        return {};
    }
    auto backend = std::make_unique<X11Connection>(display.get(), connection, screen.data);
    static_cast<void>(display.release());
    return backend;
}

}
