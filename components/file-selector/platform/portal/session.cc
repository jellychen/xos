/**
 * @file session.cc
 * @brief Talks directly to the local desktop portal over one private Unix socket per picker.
 */

#include "reply.h"
#include "request.h"
#include "../../../../common/functional/scope-exit.h"

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace XOS::FileSelector::Detail {
namespace {
using namespace Portal;

/**
 * @brief Resolve a local session socket without launching a bus or a command interpreter.
 * @return Native address, leading NUL for Linux abstract sockets, or empty if unavailable.
 * @throws std::bad_alloc If the address cannot be allocated.
 */
std::string Address() {
    if (const char* value = std::getenv("DBUS_SESSION_BUS_ADDRESS"); value && *value) {
        /*
         * Ignore remote transports and strip optional GUIDs from local addresses.
         */
        std::string_view list(value);
        while (!list.empty()) {
            const auto end   = list.find(';');
            auto       entry = list.substr(0, end);
            entry            = entry.substr(0, entry.find(','));
            if (entry.starts_with("unix:path=/")) {
                return Decode(entry.substr(10));
            }
#if defined(__linux__)
            if (entry.starts_with("unix:abstract=")) {
                auto name = Decode(entry.substr(14));
                if (!name.empty()) {
                    name.insert(name.begin(), '\0');
                    return name;
                }
            }
#endif
            if (end == list.npos) {
                break;
            }
            list.remove_prefix(end + 1);
        }
        return {};
    }

    /*
     * Modern desktop sessions normally publish a bus under the per-user runtime directory.
     */
    const char* directory = std::getenv("XDG_RUNTIME_DIR");
    return directory && *directory == '/' ? std::string(directory) + "/bus" : std::string{};
}

/**
 * @brief Send every byte of one command or binary message.
 * @param socket Borrowed session descriptor.
 * @param bytes Borrowed payload, possibly containing embedded zeros.
 * @return False on timeout or transport failure.
 */
bool Send(int socket, std::string_view bytes) noexcept {
    while (!bytes.empty()) {
        /*
         * Suppress SIGPIPE on this operation without changing application signal handlers.
         */
        const auto sent = send(socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            return false;
        }
        bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

/**
 * @brief Read exactly one bounded region from a stream.
 * @param socket Borrowed session descriptor.
 * @param output Writable region of at least count bytes.
 * @param count Expected byte count.
 * @return False for timeout, disconnect or transport error.
 */
bool Receive(int socket, char* output, std::size_t count) noexcept {
    while (count) {
        /*
         * A stream may split even a fixed-size header across several reads.
         */
        const auto received = recv(socket, output, count, 0);
        if (received < 0 && errno == EINTR) {
            continue;
        }
        if (received <= 0) {
            return false;
        }
        output += received;
        count -= static_cast<std::size_t>(received);
    }
    return true;
}

/**
 * @brief Register the caller's effective UID using the local bus EXTERNAL mechanism.
 * @param socket Connected Unix socket borrowed during negotiation.
 * @return True once the bus has switched to binary framing.
 * @throws std::bad_alloc If the handshake buffer cannot be allocated.
 */
bool Authenticate(int socket) {
    /*
     * The bus verifies the hex-encoded decimal UID against Unix peer credentials.
     */
    constexpr char kHex[] = "0123456789abcdef";
    std::string    command("\0AUTH EXTERNAL ", 15);
    for (unsigned char digit : std::to_string(geteuid())) {
        command.push_back(kHex[digit >> 4]);
        command.push_back(kHex[digit & 15]);
    }
    if (!Send(socket, command.append("\r\n"))) {
        return false;
    }

    /*
     * No binary traffic can arrive until BEGIN. Read the server line in chunks.
     */
    char        line[256];
    std::size_t count = 0;
    while (count < sizeof(line)) {
        const auto size = recv(socket, line + count, sizeof(line) - count, 0);
        if (size < 0 && errno == EINTR) {
            continue;
        }
        if (size <= 0) {
            return false;
        }
        count += static_cast<std::size_t>(size);
        const std::string_view reply(line, count);
        if (reply.ends_with("\r\n")) {
            return reply.starts_with("OK ") && Send(socket, "BEGIN\r\n");
        }
    }
    return false;
}

/**
 * @brief Receive one frame while reusing storage across bus events.
 * @param socket Borrowed session descriptor.
 * @param frame Owned buffer overwritten by this receive.
 * @param reply Decoded views valid until the frame changes.
 * @param wait Allow the user unlimited time before a signal starts arriving.
 * @return False on disconnect, timeout or a malformed frame.
 * @throws std::bad_alloc If frame storage cannot be allocated.
 */
bool Next(int socket, std::string& frame, Reply& reply, bool wait = false) {
    if (wait) {
        /*
         * Sleep in the kernel while the picker is open. Partial frame reads remain bounded.
         */
        pollfd event{socket, POLLIN, 0};
        while (poll(&event, 1, -1) < 0) {
            if (errno != EINTR) {
                return false;
            }
        }
    }
    frame.resize(16);
    if (!Receive(socket, frame.data(), frame.size())) {
        return false;
    }

    /*
     * Reject impossible lengths before allocating the variable region.
     */
    const auto size = FrameSize(frame);
    if (!size) {
        return false;
    }
    frame.resize(size);
    return Receive(socket, frame.data() + 16, size - 16) && Parse(frame, reply);
}

/**
 * @brief Wait for one correlated method reply while discarding unrelated bus notifications.
 * @param socket Borrowed session descriptor.
 * @param serial Expected reply serial.
 * @param frame Reusable frame storage.
 * @param reply Borrowed reply fields.
 * @return True for a successful method return.
 * @throws std::bad_alloc If frame storage cannot be allocated.
 */
bool Returned(int socket, unsigned serial, std::string& frame, Reply& reply) {
    while (Next(socket, frame, reply)) {
        if (reply.serial_ == serial && (reply.type_ == 2 || reply.type_ == 3)) {
            return reply.type_ == 2;
        }
    }
    return false;
}

/**
 * @brief Wait for the request handle and its matching response on the same connection.
 * @param socket Borrowed session descriptor.
 * @param frame Reusable frame storage.
 * @param owner Unique portal service name obtained from Properties.Get.
 * @return Selected paths, cancellation or a transport or protocol failure.
 * @throws std::bad_alloc If frame or selection storage cannot be allocated.
 */
Selection Await(int socket, std::string& frame, const std::string& owner) {
    /*
     * A fast dialog can send its signal before OpenFile returns the actual request handle.
     */
    Reply       reply;
    std::string handle;
    std::string early;
    while (Next(socket, frame, reply, !handle.empty())) {
        if (reply.type_ == 4 && reply.sender_ == "org.freedesktop.DBus" &&
            reply.member_ == "NameOwnerChanged") {
            /*
             * An exited service cannot finish a pending request.
             */
            Reader change(reply.body_, reply.big_endian_);
            if (change.Text() == kDesktop && change.Text() == owner) {
                return Fail(std::errc::connection_aborted);
            }
        }
        if (reply.type_ == 3 && reply.serial_ == 5) {
            return Fail(std::errc::io_error);
        }
        if (reply.sender_ != owner) {
            continue;
        }
        if (reply.type_ == 2 && reply.serial_ == 5) {
            /*
             * Copy the object path before the frame buffer is reused for signals.
             */
            Reader body(reply.body_, reply.big_endian_);
            handle = body.Text();
            if (reply.signature_ != "o" || handle.empty() || !body.Done()) {
                return Fail(std::errc::protocol_error);
            }
            if (!early.empty() && Parse(early, reply) && reply.path_ == handle) {
                return ReadSelection(reply);
            }
        } else if (
            reply.type_ == 4 && reply.interface_ == "org.freedesktop.portal.Request" &&
            reply.member_ == "Response") {
            if (handle.empty()) {
                early = frame;
            } else if (reply.path_ == handle) {
                return ReadSelection(reply);
            }
        }
    }
    return Fail(std::errc::connection_aborted);
}

/**
 * @brief Register, subscribe before opening and verify folder support.
 * @param socket Connected and authenticated descriptor.
 * @param mode Requested selection mode.
 * @param options Validated picker settings.
 * @return Complete picker outcome or the first setup failure.
 * @throws std::bad_alloc If message or path storage cannot be allocated.
 */
Selection Run(int socket, Mode mode, const Options& options) {
    /*
     * Watch the service lifetime as well as the actual response. Match rules disappear on close.
     */
    constexpr auto kOwner =
        "type='signal',sender='org.freedesktop.DBus',"
        "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
        "arg0='org.freedesktop.portal.Desktop'";
    constexpr auto kResponse =
        "type='signal',sender='org.freedesktop.portal.Desktop',"
        "interface='org.freedesktop.portal.Request',member='Response'";
    std::string frame;
    Reply       reply;
    if (!Send(socket, BusCall(1, "Hello")) || !Returned(socket, 1, frame, reply) ||
        !Send(socket, BusCall(2, "AddMatch", kOwner)) || !Returned(socket, 2, frame, reply) ||
        !Send(socket, BusCall(3, "AddMatch", kResponse)) || !Returned(socket, 3, frame, reply) ||
        !Send(socket, VersionCall(4)) || !Returned(socket, 4, frame, reply)) {
        return Fail(std::errc::operation_not_supported);
    }

    /*
     * Older portals silently ignore directory=true, which would open the wrong kind of picker.
     */
    Reader property(reply.body_, reply.big_endian_);
    if (reply.signature_ != "v" || property.Text(true) != "u" || reply.sender_.empty()) {
        return Fail(std::errc::protocol_error);
    }
    const auto version = property.Word();
    if (!property.Done() || (mode == Mode::FOLDER && version < 3)) {
        return Fail(std::errc::operation_not_supported);
    }

    /*
     * Retain only the service's unique name across the blocking dialog.
     */
    const std::string owner(reply.sender_);
    const auto        request = OpenCall(5, mode, options);
    if (request.empty()) {
        return Fail(std::errc::message_size);
    }
    if (!Send(socket, request)) {
        return Fail(std::errc::connection_aborted);
    }
    return Await(socket, frame, owner);
}

}

/**
 * @brief Connect to the current desktop session without a toolkit or external executable.
 * @param mode Validated file or directory mode.
 * @param options Settings borrowed until the portal finishes.
 * @return Owned paths, cancellation or an availability or protocol error.
 * @throws std::bad_alloc If address, message or path storage cannot be allocated.
 */
Selection SelectNative(Mode mode, const Options& options) {
    /*
     * Do not truncate addresses. Abstract names use their initial NUL as part of the address.
     */
    const auto  address = Address();
    sockaddr_un endpoint{};
    if (address.empty() || address.size() >= sizeof(endpoint.sun_path)) {
        return Fail(std::errc::not_connected);
    }
    endpoint.sun_family = AF_UNIX;
    std::memcpy(endpoint.sun_path, address.data(), address.size());
    const auto length = static_cast<socklen_t>(
        offsetof(sockaddr_un, sun_path) + address.size() + (address.front() != '\0'));

    /*
     * Keep the socket private across exec and close it on every return or exception.
     */
#ifdef SOCK_CLOEXEC
    const int descriptor = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
#else
    const int descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
#endif
    if (descriptor < 0) {
        return Selection::Failure(std::error_code(errno, std::generic_category()));
    }

    /*
     * Bound session setup and message transfers. Await separately sleeps for user input.
     */
    Common::ScopeExit cleanup([descriptor]() noexcept { close(descriptor); });
    const timeval     timeout{5, 0};
#ifndef SOCK_CLOEXEC
    if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) < 0) {
        return Selection::Failure(std::error_code(errno, std::generic_category()));
    }
#endif
    if (setsockopt(descriptor, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        setsockopt(descriptor, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
        connect(descriptor, reinterpret_cast<const sockaddr*>(&endpoint), length)) {
        return Selection::Failure(std::error_code(errno, std::generic_category()));
    }
    if (!Authenticate(descriptor)) {
        return Fail(std::errc::permission_denied);
    }
    return Run(descriptor, mode, options);
}

}
