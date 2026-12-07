/**
 * @file pointer-observation.cc
 * @brief Reads X11 pointer coordinates and observes local XInput2 desktop events.
 */

#include "../../pointer-internal.h"
#include "../../backend-internal.h"
#include "../../desktop-internal.h"
#include "observation.h"
#include "x11-display.h"

#if __has_include(<xcb/xcb.h>)
#define NXR_PLATFORM_HAS_XCB_POINTER
#include <xcb/xcb.h>

#if __has_include(<xcb/xinput.h>)
#define NXR_PLATFORM_HAS_XINPUT_POINTER
#include <xcb/xinput.h>
#endif

#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <thread>
#endif

namespace XOS::Platform::Internal {
#ifdef NXR_PLATFORM_HAS_XCB_POINTER
namespace {

/**
 * @brief Resolves XCB and optional XInput2 symbols without a load-time desktop dependency.
 */
struct XcbPointerApi {
    // These handles remain valid while callback and snapshot threads are alive.
    void* xcb_ = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    void* input_ = dlopen("libxcb-xinput.so.0", RTLD_NOW | RTLD_LOCAL);
#endif

    /**
     * @brief Resolves a function or data export from a loaded library.
     * @param library Borrowed runtime handle, possibly null.
     * @param name Exported symbol name.
     * @return Typed address of the symbol or null.
     */
    template <class T>
    static T Resolve(void* library, const char* name) {
        return library ? reinterpret_cast<T>(dlsym(library, name)) : nullptr;
    }

    decltype(&xcb_connect)    connect_    = Resolve<decltype(connect_)>(xcb_, "xcb_connect");
    decltype(&xcb_disconnect) disconnect_ = Resolve<decltype(disconnect_)>(xcb_, "xcb_disconnect");
    decltype(&xcb_connection_has_error) error_ =
        Resolve<decltype(error_)>(xcb_, "xcb_connection_has_error");
    decltype(&xcb_get_setup)            setup_ = Resolve<decltype(setup_)>(xcb_, "xcb_get_setup");
    decltype(&xcb_setup_roots_iterator) roots_ =
        Resolve<decltype(roots_)>(xcb_, "xcb_setup_roots_iterator");
    decltype(&xcb_screen_next)   next_  = Resolve<decltype(next_)>(xcb_, "xcb_screen_next");
    decltype(&xcb_query_pointer) query_ = Resolve<decltype(query_)>(xcb_, "xcb_query_pointer");
    decltype(&xcb_query_pointer_reply) reply_ =
        Resolve<decltype(reply_)>(xcb_, "xcb_query_pointer_reply");
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    decltype(&xcb_get_file_descriptor) fd_ =
        Resolve<decltype(fd_)>(xcb_, "xcb_get_file_descriptor");
    decltype(&xcb_poll_for_event) event_ = Resolve<decltype(event_)>(xcb_, "xcb_poll_for_event");
    decltype(&xcb_get_extension_data) extension_ =
        Resolve<decltype(extension_)>(xcb_, "xcb_get_extension_data");
    decltype(&xcb_request_check) check_ = Resolve<decltype(check_)>(xcb_, "xcb_request_check");
    decltype(&xcb_input_xi_query_version) version_ =
        Resolve<decltype(version_)>(input_, "xcb_input_xi_query_version");
    decltype(&xcb_input_xi_query_version_reply) version_reply_ =
        Resolve<decltype(version_reply_)>(input_, "xcb_input_xi_query_version_reply");
    decltype(&xcb_input_xi_select_events_checked) select_ =
        Resolve<decltype(select_)>(input_, "xcb_input_xi_select_events_checked");
    xcb_extension_t* input_id_ = Resolve<xcb_extension_t*>(input_, "xcb_input_id");
#endif

    /**
     * @brief Checks whether pointer snapshots can be queried.
     * @return True when the XCB operations required by a snapshot are available.
     */
    bool CanRead() const {
        return connect_ && disconnect_ && error_ && setup_ && roots_ && next_ && query_ && reply_;
    }

    /**
     * @brief Checks whether the native event-selection operations can be loaded.
     * @return True when the XInput2 extension can be queried and subscribed.
     */
    bool CanObserve() const {
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
        return CanRead() && fd_ && event_ && extension_ && check_ && version_ && version_reply_ &&
               select_ && input_id_;
#else
        return false;
#endif
    }
};

/**
 * @brief Keeps the dynamically loaded symbols valid for every subscriber.
 * @return Process-lifetime XCB entry points.
 */
const XcbPointerApi& PointerApi() {
    static const auto* api = new XcbPointerApi;
    return *api;
}

#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
/**
 * @brief Maps X11's core pointer button numbering to a portable identity.
 * @param button Button number from the raw event.
 * @return Portable identity, including auxiliary buttons.
 */
GlobalMouseButton X11MouseButton(std::uint32_t button) {
    switch (button) {
    case 1:  return GlobalMouseButton::LEFT;
    case 2:  return GlobalMouseButton::MIDDLE;
    case 3:  return GlobalMouseButton::RIGHT;
    case 8:  return GlobalMouseButton::BACK;
    case 9:  return GlobalMouseButton::FORWARD;
    default: return GlobalMouseButton::OTHER;
    }
}

/**
 * @brief Decodes a raw input event selected on the root window.
 * @param generic Event whose extension opcode matches XInput2.
 * @return Normalized event or no event when it is unrelated or a wheel release.
 */
std::optional<GlobalInputEvent> DecodeInput(const xcb_ge_generic_event_t& generic) {
    switch (generic.event_type) {
    case XCB_INPUT_RAW_KEY_PRESS:
    case XCB_INPUT_RAW_KEY_RELEASE: {
        const auto& key = reinterpret_cast<const xcb_input_raw_key_press_event_t&>(generic);
        return GlobalInputEvent{
            .kind_        = generic.event_type == XCB_INPUT_RAW_KEY_PRESS
                                ? GlobalInputEventKind::KEY_PRESSED
                                : GlobalInputEventKind::KEY_RELEASED,
            .native_code_ = key.detail};
    }
    case XCB_INPUT_RAW_MOTION:
        return GlobalInputEvent{.kind_ = GlobalInputEventKind::POINTER_MOVED};
    case XCB_INPUT_RAW_BUTTON_PRESS:
    case XCB_INPUT_RAW_BUTTON_RELEASE: {
        const auto& button  = reinterpret_cast<const xcb_input_raw_button_press_event_t&>(generic);
        const bool  pressed = generic.event_type == XCB_INPUT_RAW_BUTTON_PRESS;
        if (button.detail >= 4 && button.detail <= 7) {
            // X11 represents a wheel step as a button press followed by a release.
            if (!pressed) {
                return std::nullopt;
            }
            return GlobalInputEvent{
                .kind_     = GlobalInputEventKind::SCROLLED,
                .scroll_x_ = button.detail == 7 ? 1.0 : (button.detail == 6 ? -1.0 : 0.0),
                .scroll_y_ = button.detail == 4 ? 1.0 : (button.detail == 5 ? -1.0 : 0.0)};
        }
        return GlobalInputEvent{
            .kind_        = pressed ? GlobalInputEventKind::MOUSE_BUTTON_PRESSED
                                    : GlobalInputEventKind::MOUSE_BUTTON_RELEASED,
            .native_code_ = button.detail,
            .button_      = X11MouseButton(button.detail)};
    }
    default: return std::nullopt;
    }
}
#endif

/**
 * @brief Owns an X server connection for a snapshot reader or native event watch.
 */
class X11PointerConnection final {
public:

    /**
     * @brief Closes the connection after an optional observation worker has stopped.
     */
    ~X11PointerConnection() {
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
        if (thread_.joinable()) {
            thread_.request_stop();
            const std::uint64_t stop = 1;
            while (write(wake_, &stop, sizeof(stop)) < 0 && errno == EINTR) {
            }
            thread_.join();
        }
        if (wake_ >= 0) {
            close(wake_);
        }
#endif
        if (connection_) {
            PointerApi().disconnect_(connection_);
        }
    }

    /**
     * @brief Chooses the desktop root on a private local connection.
     * @return True when the server returned the active screen.
     */
    bool Connect() {
        const auto& api    = PointerApi();
        int         screen = 0;
        connection_        = api.connect_(nullptr, &screen);
        if (!connection_ || api.error_(connection_)) {
            return false;
        }
        auto roots = api.roots_(api.setup_(connection_));
        while (screen-- > 0 && roots.rem) {
            api.next_(&roots);
        }
        if (!roots.rem) {
            return false;
        }
        root_ = roots.data->root;
        return true;
    }

    /**
     * @brief Reads the pointer in root-window coordinates without collecting other input.
     * @return The pointer snapshot or an error if the pointer is on another X screen.
     */
    Result<PointerPosition> Read() const {
        const auto&                                                      api = PointerApi();
        std::unique_ptr<xcb_query_pointer_reply_t, decltype(&std::free)> position(
            api.reply_(connection_, api.query_(connection_, root_), nullptr), std::free);
        if (!position || !position->same_screen) {
            return Unavailable("The pointer is outside the current X11 screen");
        }
        return PointerPosition{
            static_cast<double>(position->root_x), static_cast<double>(position->root_y)};
    }

    /**
     * @brief Checks whether a cached snapshot connection is still usable.
     * @return True when the native connection remains open.
     */
    bool Connected() const {
        return connection_ && !PointerApi().error_(connection_);
    }

#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    /**
     * @brief Negotiates the requested XInput2 version with the local display.
     * @param minor Required minimum XInput2 minor version.
     * @return The extension opcode or a support or connection error.
     */
    Result<std::uint8_t> InputExtension(std::uint16_t minor) const {
        const auto& api       = PointerApi();
        const auto* extension = api.extension_(connection_, api.input_id_);
        if (!extension || !extension->present) {
            return Unsupported();
        }
        std::unique_ptr<xcb_input_xi_query_version_reply_t, decltype(&std::free)> version(
            api.version_reply_(connection_, api.version_(connection_, 2, minor), nullptr),
            std::free);
        if (!version) {
            return Unavailable("XInput2 version negotiation failed");
        }
        if (version->major_version < 2 ||
            (version->major_version == 2 && version->minor_version < minor)) {
            return Unsupported();
        }
        return extension->major_opcode;
    }

    /**
     * @brief Selects the requested XInput2 events on the root window.
     * @param events Raw event mask.
     * @param minor Minimum XInput2 minor version.
     * @param signal Callback receiving decoded input.
     * @return Success or a native support or registration error.
     */
    ActionResult Start(std::uint32_t events, std::uint16_t minor, GlobalInputCallback signal) {
        const auto extension = InputExtension(minor);
        if (const auto* error = std::get_if<Error>(&extension)) {
            return *error;
        }
        const auto& api = PointerApi();
        // The extension consumes a variable-length mask immediately following its fixed header.
        static_assert(sizeof(xcb_input_event_mask_t) == sizeof(std::uint32_t));
        alignas(std::uint32_t) std::array<xcb_input_event_mask_t, 2> mask{};
        mask[0] = {XCB_INPUT_DEVICE_ALL_MASTER, 1};
        std::memcpy(&mask[1], &events, sizeof(events));
        const auto selected = api.select_(connection_, root_, 1, mask.data());
        std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
            api.check_(connection_, selected), std::free);
        if (error || api.error_(connection_)) {
            return Unavailable("The X11 server rejected the desktop input subscription");
        }
        wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (wake_ < 0) {
            return Unavailable("Could not create an X input cancellation descriptor");
        }
        thread_ = std::jthread(
            [this, opcode = std::get<std::uint8_t>(extension), signal = std::move(signal)](
                std::stop_token stop) { Run(opcode, signal, stop); });
        return std::monostate{};
    }
#endif

private:

#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    /**
     * @brief Waits for selected input events or the cancellation descriptor.
     * @param opcode Extension opcode reported by the server.
     * @param signal Input event callback.
     * @param stop Cancellation token checked even when the input queue is busy.
     */
    void Run(std::uint8_t opcode, const GlobalInputCallback& signal, std::stop_token stop) const {
        const auto&           api = PointerApi();
        std::array<pollfd, 2> ready{
            {{wake_, POLLIN, 0}, {api.fd_(connection_), POLLIN, 0}}
        };
        while (!stop.stop_requested()) {
            // Stop promptly even while the X server is still producing events.
            while (!stop.stop_requested()) {
                std::unique_ptr<xcb_generic_event_t, decltype(&std::free)> event(
                    api.event_(connection_), std::free);
                if (!event) {
                    break;
                }
                if (event->response_type == XCB_GE_GENERIC) {
                    const auto& generic = reinterpret_cast<const xcb_ge_generic_event_t&>(*event);
                    if (generic.extension == opcode) {
                        if (const auto input = DecodeInput(generic)) {
                            signal(*input);
                        }
                    }
                }
            }
            if (stop.stop_requested()) {
                return;
            }
            if (api.error_(connection_)) {
                break;
            }
            const auto polled = poll(ready.data(), ready.size(), -1);
            if (polled < 0 && errno == EINTR) {
                continue;
            }
            if (ready[0].revents) {
                return;
            }
            if (polled < 0 || (ready[1].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                break;
            }
        }
        if (!stop.stop_requested()) {
            signal({.kind_ = GlobalInputEventKind::SOURCE_LOST});
        }
    }

    // The event descriptor wakes the run loop before the X connection is closed.
    int          wake_ = -1;
    std::jthread thread_;
#endif
    // Each instance is read only on its owning snapshot or notification thread.
    xcb_connection_t* connection_ = nullptr;
    xcb_window_t      root_       = XCB_NONE;
};

}  // namespace
#endif

/**
 * @brief Checks whether this Linux session supports the available X11 pointer implementation.
 * @return True when XCB supports the reader and the session does not enforce Wayland isolation.
 */
bool HasLinuxPointerSupport() {
#ifdef NXR_PLATFORM_HAS_XCB_POINTER
    return !HasWaylandSession() && PointerApi().CanRead();
#else
    return false;
#endif
}

/**
 * @brief Reads the current pointer location from the desktop session.
 * @return Global desktop coordinates or a native availability error.
 */
Result<PointerPosition> ReadNativePointerPosition() {
#ifdef NXR_PLATFORM_HAS_XCB_POINTER
    if (HasLinuxPointerSupport()) {
        if (!HasLocalX11()) {
            return Unavailable("Reading the global pointer requires a local X11 session");
        }
        // Reuse the connection on a subscription's worker so movement does not reconnect each time.
        thread_local std::unique_ptr<X11PointerConnection> connection;
        if (!connection || !connection->Connected()) {
            connection = std::make_unique<X11PointerConnection>();
            if (!connection->Connect()) {
                connection.reset();
                return Unavailable("The local X11 pointer service could not be opened");
            }
        }
        return connection->Read();
    }
#endif
    return Unsupported();
}

/**
 * @brief Reports the preferred observation mode before a subscription attaches.
 * @return Native notifications with sampling when available, or sampling alone.
 */
ObservationSource NativePointerObservationSource() {
#ifdef NXR_PLATFORM_HAS_XCB_POINTER
    if (HasLocalX11() && PointerApi().CanObserve()) {
        return ObservationSource::NATIVE_AND_SAMPLED;
    }
#endif
    return ObservationSource::SAMPLED;
}

/**
 * @brief Registers a native listener for pointer movement within the desktop session.
 * @param signal Wake callback for the owning status worker.
 * @return Native observation token, or an empty token when registration is unavailable.
 */
NativeObservation ObserveNativePointer(SignalStatus signal) {
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    if (NativePointerObservationSource() == ObservationSource::NATIVE_AND_SAMPLED) {
        auto watch = std::make_shared<X11PointerConnection>();
        if (watch->Connect()) {
            const auto started = watch->Start(
                XCB_INPUT_XI_EVENT_MASK_RAW_MOTION,
                0,
                [signal = std::move(signal)](const GlobalInputEvent& event) {
                    signal(
                        event.kind_ == GlobalInputEventKind::SOURCE_LOST ? StatusSignal::SOURCE_LOST
                                                                         : StatusSignal::REFRESH);
                });
            if (std::holds_alternative<std::monostate>(started)) {
                return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
            }
        }
    }
#else
    (void)signal;
#endif
    return {};
}

/**
 * @brief Checks whether this session exposes permitted XInput2 raw events.
 * @return Available, unavailable local display, or unsupported input provider.
 */
Availability QueryNativeGlobalInput() {
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    if (HasWaylandSession() || !PointerApi().CanObserve()) {
        return Availability::UNSUPPORTED;
    }
    X11PointerConnection connection;
    if (!HasLocalX11() || !connection.Connect()) {
        return Availability::UNAVAILABLE;
    }
    // XI 2.1 retains raw events when another X11 client holds an input grab.
    const auto  result = connection.InputExtension(1);
    const auto* error  = std::get_if<Error>(&result);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
#else
    return Availability::UNSUPPORTED;
#endif
}

/**
 * @brief Subscribes to raw input on the local X11 display.
 * @param device Input devices to observe.
 * @param signal Internal input event callback.
 * @return Native token or a session, dependency or registration error.
 */
Result<std::shared_ptr<void>> ObserveNativeGlobalInput(
    [[maybe_unused]] GlobalInputDevice   device,
    [[maybe_unused]] GlobalInputCallback signal) {
#ifdef NXR_PLATFORM_HAS_XINPUT_POINTER
    if (HasWaylandSession() || !PointerApi().CanObserve()) {
        return Unsupported();
    }
    auto watch = std::make_shared<X11PointerConnection>();
    if (!HasLocalX11() || !watch->Connect()) {
        return Unavailable("Global input requires a local X11 display");
    }
    std::uint32_t events = 0;
    if (device != GlobalInputDevice::MOUSE) {
        events |= XCB_INPUT_XI_EVENT_MASK_RAW_KEY_PRESS | XCB_INPUT_XI_EVENT_MASK_RAW_KEY_RELEASE;
    }
    if (device != GlobalInputDevice::KEYBOARD) {
        events |= XCB_INPUT_XI_EVENT_MASK_RAW_BUTTON_PRESS |
                  XCB_INPUT_XI_EVENT_MASK_RAW_BUTTON_RELEASE | XCB_INPUT_XI_EVENT_MASK_RAW_MOTION;
    }
    auto started = watch->Start(events, 1, std::move(signal));
    if (auto* error = std::get_if<Error>(&started)) {
        return std::move(*error);
    }
    return std::shared_ptr<void>(std::move(watch));
#else
    return Unsupported();
#endif
}

}  // namespace XOS::Platform::Internal
