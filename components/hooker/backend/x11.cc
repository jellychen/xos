/**
 * @file x11.cc
 * @brief Observes X11 core device events using the RECORD extension.
 */

#include "session.h"

#include "keys.h"

#if defined(NXR_HOOKER_XKB)
#include "x11-key-names.h"
#endif

#include <xcb/record.h>
#include <xcb/xcbext.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <poll.h>
#include <string_view>

namespace XOS::Hooker::Detail {

namespace {

/**
 * @brief Names the RECORD reply categories consumed by a device-only context.
 */
enum class RecordCategory : std::uint8_t {
    /**
     * @brief Batch of captured device events.
     */
    FROM_SERVER = 0,
    /**
     * @brief The server accepted the capture request.
     */
    START_OF_DATA = 4,
    /**
     * @brief The server ended the capture stream.
     */
    END_OF_DATA = 5,
};

/**
 * @brief Maps server keycodes to physical positions for the lifetime of a session.
 */
using KeyMap = std::array<Key, 256>;

#if defined(NXR_HOOKER_XKB)
/**
 * @brief Resolve portable positions once before the connection switches to RECORD streaming.
 * @param connection Borrowed X11 connection that has not started capture.
 * @return A keycode-indexed table, with UNKNOWN for unavailable positions.
 */
[[nodiscard]] KeyMap ReadKeyMap(xcb_connection_t* connection) noexcept {
    char names[256][4]{};
    NxrHookerReadX11KeyNames(connection, names);

    KeyMap keys{};
    for (std::size_t code = 0; code < keys.size(); ++code) {
        std::string_view name(names[code], sizeof(names[code]));
        // XKB pads short names to four bytes. Only the position name participates in lookup.
        while (!name.empty() && (name.back() == '\0' || name.back() == ' ')) {
            name.remove_suffix(1);
        }
        if (!name.empty()) {
            keys[code] = TranslateXkbName(name);
        }
    }
    return keys;
}
#endif

/**
 * @brief Categorize errors from a checked X11 request.
 * @param message Description of the rejected request.
 * @param code X11 error code returned by the server.
 * @return Recovery category and original protocol code.
 */
[[nodiscard]] Error DescribeFailure(std::string_view message, std::uint8_t code) noexcept {
    if (code == XCB_ACCESS) {
        return {ErrorCode::PERMISSION_DENIED, message, code};
    }
    if (code == XCB_ALLOC) {
        return {ErrorCode::RESOURCE_EXHAUSTED, message, code};
    }
    return {ErrorCode::SYSTEM_ERROR, message, code};
}

/**
 * @brief Convert conventional X11 core input to the shared event vocabulary.
 * @param native Core event in the recording client's byte order.
 * @param keys Portable physical positions indexed by the server's keycode.
 * @return A normalized event, or empty for an invalid or redundant pointer marker.
 */
[[nodiscard]] std::optional<Event> Translate(
    const xcb_key_press_event_t& native,
    const KeyMap&                keys) noexcept {
    Event event;
    switch (native.response_type) {
    case XCB_KEY_PRESS:
    case XCB_KEY_RELEASE:
        event.type_ =
            native.response_type == XCB_KEY_PRESS ? EventType::KEY_DOWN : EventType::KEY_UP;
        event.key_code_ = native.detail;
        event.key_      = keys[native.detail];
        break;
    case XCB_MOTION_NOTIFY:
        event.type_ = EventType::MOUSE_MOVE;
        event.position_ =
            Point{static_cast<double>(native.root_x), static_cast<double>(native.root_y)};
        break;
    case XCB_BUTTON_PRESS:
    case XCB_BUTTON_RELEASE:
        // The core protocol uses buttons 4 through 7 to represent standard scroll steps.
        if (native.detail >= 4 && native.detail <= 7) {
            if (native.response_type == XCB_BUTTON_RELEASE) {
                return std::nullopt;
            }
            event.type_ = EventType::MOUSE_SCROLL;
            switch (native.detail) {
            case 4: event.scroll_y_ = 1; break;
            case 5: event.scroll_y_ = -1; break;
            case 6: event.scroll_x_ = -1; break;
            case 7: event.scroll_x_ = 1; break;
            }
            break;
        }
        if (native.detail == 0) {
            return std::nullopt;
        }
        event.type_ =
            native.response_type == XCB_BUTTON_PRESS ? EventType::MOUSE_DOWN : EventType::MOUSE_UP;
        switch (native.detail) {
        case 2:  event.button_ = 3; break;
        case 3:  event.button_ = 2; break;
        default: event.button_ = native.detail > 7 ? native.detail - 4 : native.detail; break;
        }
        break;
    default: return std::nullopt;
    }

    return event;
}

/**
 * @brief Decode a complete RECORD reply containing core device events.
 * @param session Destination for decoded events.
 * @param reply Borrowed reply with unprefixed device events.
 * @param keys Physical key position table for the current display.
 * @return True if the reply conforms to the negotiated device-only format.
 */
[[nodiscard]] bool PublishEvents(
    Session&                                 session,
    const xcb_record_enable_context_reply_t& reply,
    const KeyMap&                            keys) noexcept {
    // Core X11 wire events are 32 bytes. The generated struct may omit trailing wire padding.
    constexpr std::size_t kEventBytes = 32;
    static_assert(sizeof(xcb_key_press_event_t) <= kEventBytes);
    const int length = xcb_record_enable_context_data_length(&reply);
    if (reply.element_header != 0 || reply.xid_base != 0 || reply.client_swapped != 0 ||
        length < 0 || static_cast<std::size_t>(length) % kEventBytes != 0) {
        return false;
    }

    const auto* data = xcb_record_enable_context_data(&reply);
    for (std::size_t index = 0; index < static_cast<std::size_t>(length) && !session.IsStopping();
         index += kEventBytes) {
        xcb_key_press_event_t native{};
        std::memcpy(&native, data + index, sizeof(native));
        if (const auto event = Translate(native, keys)) {
            session.Publish(*event);
        }
    }
    return true;
}

/**
 * @brief Consume RECORD replies without letting an idle X11 connection block shutdown.
 * @param session Destination for captured input and readiness notifications.
 * @param connection Borrowed XCB connection that owns both the context and reply stream.
 * @param sequence Sequence of the multi-reply EnableContext request.
 * @param keys Physical key position table for the current display.
 * @return A termination error, or the stopped result when the caller requests shutdown.
 */
[[nodiscard]] Error ReadStream(
    Session&          session,
    xcb_connection_t* connection,
    unsigned int      sequence,
    const KeyMap&     keys) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool       ready    = false;
    pollfd     socket{xcb_get_file_descriptor(connection), POLLIN, 0};

    while (!session.IsStopping()) {
        // A checked reply returns a protocol error without installing an Xlib process-wide handler.
        void*                rawReply = nullptr;
        xcb_generic_error_t* rawError = nullptr;
        const bool received = xcb_poll_for_reply(connection, sequence, &rawReply, &rawError);
        const std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(rawError, std::free);
        const std::unique_ptr<xcb_record_enable_context_reply_t, decltype(&std::free)> reply(
            static_cast<xcb_record_enable_context_reply_t*>(rawReply), std::free);
        if (error) {
            return DescribeFailure("The X11 server rejected RECORD capture.", error->error_code);
        }

        // Consume available replies first so buffered events survive an orderly server shutdown.
        if (reply) {
            const auto category = static_cast<RecordCategory>(reply->category);
            if (!ready && category == RecordCategory::START_OF_DATA) {
                ready = true;
                session.SetReady();
                continue;
            }
            if (ready && category == RecordCategory::FROM_SERVER &&
                PublishEvents(session, *reply, keys)) {
                continue;
            }
            if (category == RecordCategory::END_OF_DATA) {
                return {ErrorCode::BACKEND_DISCONNECTED, "The X11 server ended RECORD capture."};
            }
            return {
                ErrorCode::BACKEND_DISCONNECTED, "The X11 RECORD stream sent an unexpected reply."};
        }

        const int connectionError = xcb_connection_has_error(connection);
        if (received || connectionError != 0) {
            return {
                ErrorCode::BACKEND_DISCONNECTED,
                "The X11 display connection closed.",
                static_cast<std::uint32_t>(connectionError)};
        }
        if (!ready && std::chrono::steady_clock::now() >= deadline) {
            return {
                ErrorCode::SESSION_UNAVAILABLE,
                "The X11 server did not acknowledge RECORD capture."};
        }

        // Drain unrelated events that XCB can queue during connection-wide notifications.
        // Limit each batch so a busy X server cannot starve the capture replies.
        for (int i = 0; i < 32; ++i) {
            auto* unrelated = xcb_poll_for_queued_event(connection);
            if (!unrelated) {
                break;
            }
            std::free(unrelated);
        }
        if (poll(&socket, 1, kStopIntervalMs) < 0 && errno != EINTR) {
            return {
                ErrorCode::SYSTEM_ERROR,
                "Could not wait for X11 input.",
                static_cast<std::uint32_t>(errno)};
        }
    }
    return kStopped;
}

}  // namespace

/**
 * @brief Open the X11 display and capture the requested core device events.
 * @param session Destination for capture events and lifecycle transitions.
 * @return Platform, connection, permission, or shutdown status.
 */
Error Run(Session& session) noexcept {
    const char* sessionType = std::getenv("XDG_SESSION_TYPE");
    const char* wayland     = std::getenv("WAYLAND_DISPLAY");
    if ((sessionType && std::string_view(sessionType) == "wayland") ||
        ((!sessionType || !*sessionType) && wayland && *wayland)) {
        return {
            ErrorCode::UNSUPPORTED,
            "The Wayland session does not expose a desktop-wide passive input hook."};
    }

    const char* display = std::getenv("DISPLAY");
    if (!display || !*display) {
        return {
            ErrorCode::SESSION_UNAVAILABLE,
            "Start the input hook from an X11 session with DISPLAY set."};
    }

    // One private connection owns the context. Disconnecting also frees it on the server.
    const std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection(
        xcb_connect(display, nullptr), xcb_disconnect);
    if (!connection) {
        return {ErrorCode::RESOURCE_EXHAUSTED, "Could not allocate an X11 connection."};
    }
    const int connectionError = xcb_connection_has_error(connection.get());
    if (connectionError != 0) {
        return {
            ErrorCode::SESSION_UNAVAILABLE,
            "Could not open the X11 display. Check DISPLAY and Xauthority.",
            static_cast<std::uint32_t>(connectionError)};
    }

    const auto* extension = xcb_get_extension_data(connection.get(), &xcb_record_id);
    if (!extension || !extension->present) {
        return {ErrorCode::UNSUPPORTED, "The X11 server does not expose the RECORD extension."};
    }
    const xcb_record_context_t context = xcb_generate_id(connection.get());
    if (context == static_cast<xcb_record_context_t>(-1)) {
        return {ErrorCode::RESOURCE_EXHAUSTED, "Could not allocate an X11 RECORD context ID."};
    }

    // Request device events only so each event is observed once, independent of client delivery.
    const Devices                  devices = session.GetDevices();
    const xcb_record_client_spec_t clients = XCB_RECORD_CS_ALL_CLIENTS;
#if defined(NXR_HOOKER_XKB)
    // The checked RECORD creation below synchronizes this earlier extension lookup.
    if (devices != Devices::MOUSE) {
        NxrHookerPrefetchX11KeyNames(connection.get());
    }
#endif
    xcb_record_range_t range{};
    range.device_events.first = devices == Devices::MOUSE ? XCB_BUTTON_PRESS : XCB_KEY_PRESS;
    range.device_events.last  = devices == Devices::KEYBOARD ? XCB_KEY_RELEASE : XCB_MOTION_NOTIFY;
    const auto create =
        xcb_record_create_context_checked(connection.get(), context, 0, 1, 1, &clients, &range);
    const std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
        xcb_request_check(connection.get(), create), std::free);
    if (error) {
        return DescribeFailure("Could not create the X11 RECORD context.", error->error_code);
    }

    // XKB is optional. Without it, raw keyboard events still carry their native keycodes.
    KeyMap keys{};
#if defined(NXR_HOOKER_XKB)
    if (devices != Devices::MOUSE) {
        keys = ReadKeyMap(connection.get());
    }
#endif

    const auto stream = xcb_record_enable_context(connection.get(), context);
    if (xcb_flush(connection.get()) <= 0) {
        return {
            ErrorCode::BACKEND_DISCONNECTED,
            "The X11 display disconnected while enabling RECORD.",
            static_cast<std::uint32_t>(xcb_connection_has_error(connection.get()))};
    }
    return ReadStream(session, connection.get(), stream.sequence, keys);
}

}  // namespace XOS::Hooker::Detail
