/**
 * @file posix.cc
 * @brief Transports local IPC over nonblocking Unix domain sockets.
 */

#include "target.h"

#if defined(XOS_IPC_BACKEND_POSIX)

#include "native-listener.h"

#include "endpoint-name.h"
#include "posix-descriptor.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/uio.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#elif defined(__sun)
#include <ucred.h>
#endif

// Older Android SDKs expose accept but not accept4.
#if defined(__linux__) && (!defined(__ANDROID_API__) || __ANDROID_API__ >= 21)
#define XOS_IPC_ATOMIC_SOCKET_FLAGS 1
#endif

namespace XOS::Ipc {

/**
 * @brief Reports that a Unix socket backend was built.
 * @return True.
 */
bool IsSupported() noexcept {
    return true;
}

namespace Detail {
namespace {

/**
 * @brief Limits the native listener's connection queue.
 */
constexpr int kConnectionBacklog = 16;

/**
 * @brief Converts missing runtime capabilities to the portable unsupported error.
 * @param code Error number from the failed system call.
 * @return Unsupported or the original POSIX error.
 */
std::error_code PosixError(int code = errno) noexcept {
    if (code == EAFNOSUPPORT || code == EPROTONOSUPPORT || code == ENOPROTOOPT || code == ENOSYS ||
        code == EOPNOTSUPP || code == ENOTSUP) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return {code, std::generic_category()};
}

/**
 * @brief Chooses a short per-user directory shared by independently launched processes.
 * @return Native directory path or an error if the system temporary root is unsafe.
 */
Result<std::filesystem::path> DefaultDirectory() {
    using PathResult = Result<std::filesystem::path>;
#if defined(__ANDROID__) || defined(__OHOS__) || defined(__OPENHARMONY__) || \
    (defined(__APPLE__) && !TARGET_OS_OSX && !TARGET_OS_MACCATALYST)
    // An application sandbox supplies its own private location to share with its peer.
    return PathResult::Failure(std::make_error_code(std::errc::invalid_argument));
#else
    struct stat root{};
    if (stat("/tmp", &root) != 0) {
        return PathResult::Failure(PosixError());
    }
    // The sticky bit prevents other users from replacing our entry in a shared writable root.
    if (!S_ISDIR(root.st_mode) || root.st_uid != 0 ||
        ((root.st_mode & 0022) != 0 && (root.st_mode & S_ISVTX) == 0)) {
        return PathResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return PathResult::Success(
        std::filesystem::path("/tmp") / ("xos-ipc-" + std::to_string(geteuid())));
#endif
}

/**
 * @brief Verifies the selected runtime directory and resolves its socket path.
 * @param endpoint Application-qualified name and runtime directory.
 * @param binding True when the default directory can be created for publishing.
 * @return Native socket path or an argument, access or length error.
 */
Result<std::filesystem::path> ResolvePath(const Endpoint& endpoint, bool binding) {
    using PathResult      = Result<std::filesystem::path>;
    const bool useDefault = endpoint.directory_.empty();
    if (!IsEndpointName(endpoint.name_) ||
        (!useDefault && (!endpoint.directory_.is_absolute() ||
                         endpoint.directory_.native().find('\0') != std::string::npos))) {
        return PathResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto selected = useDefault ? DefaultDirectory()
                               : PathResult::Success(endpoint.directory_.lexically_normal());
    if (!selected) {
        return PathResult::Failure(selected.GetError());
    }
    auto& directory = selected.GetValue();
    if (!directory.has_filename() && directory.has_relative_path()) {
        directory = directory.parent_path();
    }
    if (useDefault && binding && mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
        return PathResult::Failure(PosixError());
    }
    struct stat status{};
    if (lstat(directory.c_str(), &status) != 0) {
        return PathResult::Failure(PosixError());
    }
    if (!S_ISDIR(status.st_mode) || status.st_uid != geteuid() || (status.st_mode & 0077) != 0) {
        return PathResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    auto path = directory / (endpoint.name_ + ".sock");
    if (path.native().size() >= sizeof(sockaddr_un::sun_path)) {
        return PathResult::Failure(std::make_error_code(std::errc::filename_too_long));
    }
    return PathResult::Success(std::move(path));
}

/**
 * @brief Encodes a previously size-checked path in the platform address.
 * @tparam SocketAddress Native Unix address layout, optionally including a length byte.
 * @param path Resolved socket path.
 * @return Native address and its length.
 */
template <class SocketAddress = sockaddr_un>
std::pair<SocketAddress, socklen_t> Address(const std::filesystem::path& path) noexcept {
    SocketAddress address{};
    address.sun_family = AF_UNIX;
    const auto length  = offsetof(SocketAddress, sun_path) + path.native().size() + 1;
    std::memcpy(address.sun_path, path.c_str(), path.native().size() + 1);
    if constexpr (requires { address.sun_len; }) {
        address.sun_len = static_cast<decltype(address.sun_len)>(length);
    }
    return {address, static_cast<socklen_t>(length)};
}

/**
 * @brief Makes a socket nonblocking, close-on-exec and safe to write after peer exit.
 * @param socket Borrowed socket descriptor.
 * @return Empty error on success or the failed operation's error.
 */
std::error_code ConfigureSocket(int socket) noexcept {
#if !defined(XOS_IPC_ATOMIC_SOCKET_FLAGS)
    if (fcntl(socket, F_SETFD, FD_CLOEXEC) < 0 || fcntl(socket, F_SETFL, O_NONBLOCK) < 0) {
        return PosixError();
    }
#endif
#if defined(__APPLE__) || (!defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE))
    const int noSignal = 1;
    if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal)) < 0) {
        // An accepted socket can already be disconnected when this option is set.
        const auto error = errno;
        return error == EINVAL ? std::make_error_code(std::errc::not_connected) : PosixError(error);
    }
#elif !defined(MSG_NOSIGNAL)
    static_cast<void>(socket);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
#if defined(__APPLE__)
    // Darwin's default Unix socket buffers can be smaller than one legal IPC frame.
    // Respect larger system defaults and continue with the native sizes if tuning is denied.
    constexpr int kFrameCapacity = static_cast<int>(kMaxMessageSize + sizeof(std::uint32_t));
    for (const int option : {SO_SNDBUF, SO_RCVBUF}) {
        int       current = 0;
        socklen_t length  = sizeof(current);
        if (getsockopt(socket, SOL_SOCKET, option, &current, &length) == 0 &&
            current < kFrameCapacity) {
            setsockopt(socket, SOL_SOCKET, option, &kFrameCapacity, sizeof(kFrameCapacity));
        }
    }
#endif
    static_cast<void>(socket);
    return {};
}

/**
 * @brief Opens and configures a Unix stream socket.
 * @return Owned socket or an error.
 */
Result<Descriptor> OpenSocket() {
#if defined(XOS_IPC_ATOMIC_SOCKET_FLAGS)
    Descriptor socket(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
#else
    Descriptor socket(::socket(AF_UNIX, SOCK_STREAM, 0));
#endif
    if (socket.Get() < 0) {
        return Result<Descriptor>::Failure(PosixError());
    }
    if (const auto error = ConfigureSocket(socket.Get())) {
        return Result<Descriptor>::Failure(error);
    }
    return Result<Descriptor>::Success(std::move(socket));
}

/**
 * @brief Waits for readiness, using the same deadline across interruptions.
 * @param socket Borrowed descriptor.
 * @param events Poll interest. Hangup and errors also wake the subsequent system call.
 * @param deadline Absolute deadline.
 * @return Empty error on readiness, or a timeout or system error.
 */
std::error_code Wait(int socket, short events, IoDeadline deadline) noexcept {
    for (;;) {
        if (const auto error = deadline.Error()) {
            return error;
        }
        const auto remaining = deadline.WaitTime();
        const auto timeout =
            remaining.count() > INT_MAX ? INT_MAX : static_cast<int>(remaining.count());
        pollfd     pollSocket{socket, events, 0};
        const auto ready = poll(&pollSocket, 1, timeout);
        if (ready > 0) {
            return {};
        }
        if (ready < 0 && errno != EINTR) {
            return PosixError();
        }
    }
}

/**
 * @brief Ensures the kernel reports the peer as belonging to the current effective user.
 * @param socket Connected socket.
 * @return Empty error for a same-user peer, or an access or system error.
 */
std::error_code CheckPeer(int socket) noexcept {
#if defined(__linux__)
    ucred     credentials{};
    socklen_t size = sizeof(credentials);
    if (getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0) {
        return PosixError();
    }
    const auto user = credentials.uid;
#elif defined(__sun)
    ucred_t* credentials = nullptr;
    if (getpeerucred(socket, &credentials) != 0) {
        return PosixError();
    }
    const auto user = ucred_geteuid(credentials);
    ucred_free(credentials);
#else
    uid_t user{};
    gid_t group{};
    if (getpeereid(socket, &user, &group) != 0) {
        return PosixError();
    }
#endif
    return user == geteuid() ? std::error_code{}
                             : std::make_error_code(std::errc::permission_denied);
}

/**
 * @brief Transfers bytes after readiness without exceeding the caller's deadline.
 * @param socket Borrowed connected socket.
 * @param events Poll interest.
 * @param deadline Absolute time limit.
 * @param transfer Performs one nonblocking operation on the supplied data.
 * @return Native byte count or an error. A read can return zero on peer closure.
 */
template <class Transfer>
Result<std::size_t>
TransferBytes(int socket, short events, IoDeadline deadline, const Transfer& transfer) {
    using CountResult = Result<std::size_t>;
    while (!deadline.Error()) {
        const auto count = transfer();
        if (count >= 0) {
            return CountResult::Success(static_cast<std::size_t>(count));
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            return CountResult::Failure(PosixError());
        }
        if (const auto error = Wait(socket, events, deadline)) {
            return CountResult::Failure(error);
        }
    }
    return CountResult::Failure(deadline.Error());
}

/**
 * @brief Owns a connected nonblocking Unix socket.
 */
class PosixChannel final : public NativeChannel {
public:

    /**
     * @brief Takes ownership of a configured socket.
     * @param socket Connected stream.
     */
    explicit PosixChannel(Descriptor socket) noexcept : socket_(std::move(socket)) {
    }

    /**
     * @brief Reads bytes while the socket is readable.
     * @param target Borrowed destination.
     * @param deadline Absolute time limit.
     * @return Received byte count, zero on peer closure, or an error.
     */
    Result<std::size_t> Read(std::span<std::uint8_t> target, IoDeadline deadline) override {
        return TransferBytes(socket_.Get(), POLLIN, deadline, [&] {
            return recv(socket_.Get(), target.data(), target.size(), 0);
        });
    }

    /**
     * @brief Writes both pieces of a frame without copying or changing signal disposition.
     * @param prefix Remaining header bytes.
     * @param body Remaining payload bytes.
     * @param deadline Absolute time limit.
     * @return Written byte count or an error.
     */
    Result<std::size_t> Write(
        std::span<const std::uint8_t> prefix,
        std::span<const std::uint8_t> body,
        IoDeadline                    deadline) override {
#if defined(MSG_NOSIGNAL) && !defined(__APPLE__)
        constexpr int kSendFlags = MSG_NOSIGNAL;
#else
        constexpr int kSendFlags = 0;
#endif
#if defined(__linux__)
        constexpr auto kGatherLimit = kSmallFrameSize;
#else
        // A medium frame fits in one native send. Keep bulk payloads on the direct path.
        constexpr std::size_t kGatherLimit = 8 * 1024;
#endif
        if (prefix.empty() || body.empty() || prefix.size() + body.size() > kGatherLimit) {
            const auto source = prefix.empty() ? body : prefix;
            return TransferBytes(socket_.Get(), POLLOUT, deadline, [&] {
                return send(socket_.Get(), source.data(), source.size(), kSendFlags);
            });
        }

        // sendmsg reads from iovec even though the same native type serves receive operations.
        std::array<iovec, 2> buffers{
            {
             {const_cast<std::uint8_t*>(prefix.data()), prefix.size()},
             {const_cast<std::uint8_t*>(body.data()), body.size()},
             }
        };
        msghdr message{};
        message.msg_iov    = buffers.data();
        message.msg_iovlen = static_cast<decltype(message.msg_iovlen)>(buffers.size());
        return TransferBytes(socket_.Get(), POLLOUT, deadline, [&] {
            return sendmsg(socket_.Get(), &message, kSendFlags);
        });
    }

private:

    /**
     * @brief Connected native stream.
     */
    Descriptor socket_;
};

/**
 * @brief Serializes publishers and stale socket recovery at one address.
 * @param path Published socket path. Its sibling lock file is kept across listener lifetimes.
 * @return Held lock or an error. An existing live owner reports address_in_use.
 */
Result<Descriptor> LockEndpoint(const std::filesystem::path& path) {
    const auto lockPath = path.native() + ".lock";
    Descriptor lock(
        open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600));
    if (lock.Get() < 0) {
        return Result<Descriptor>::Failure(PosixError());
    }
    struct stat status{};
    if (fstat(lock.Get(), &status) != 0) {
        return Result<Descriptor>::Failure(PosixError());
    }
    if (!S_ISREG(status.st_mode) || status.st_uid != geteuid() || (status.st_mode & 0077) != 0) {
        return Result<Descriptor>::Failure(std::make_error_code(std::errc::permission_denied));
    }
    if (flock(lock.Get(), LOCK_EX | LOCK_NB) != 0) {
        const auto error =
            errno == EWOULDBLOCK ? std::make_error_code(std::errc::address_in_use) : PosixError();
        return Result<Descriptor>::Failure(error);
    }
    return Result<Descriptor>::Success(std::move(lock));
}

/**
 * @brief Checks that the directory entry is still the observed socket node.
 * @param current Entry to check.
 * @param observed Socket node captured earlier.
 * @return True when both refer to the same socket.
 */
bool IsSameSocket(const struct stat& current, const struct stat& observed) noexcept {
    return S_ISSOCK(current.st_mode) && current.st_dev == observed.st_dev &&
           current.st_ino == observed.st_ino;
}

/**
 * @brief Removes a stale socket left by an interrupted listener.
 * @param path Address protected by the held interprocess lock.
 * @param address Encoded Unix address.
 * @param length Native address length.
 * @return Empty error if clear, or an error when the path cannot be reclaimed safely.
 */
std::error_code
ClearStale(const std::filesystem::path& path, const sockaddr_un& address, socklen_t length) {
    struct stat status{};
    if (lstat(path.c_str(), &status) != 0) {
        return errno == ENOENT ? std::error_code{} : PosixError();
    }
    if (!S_ISSOCK(status.st_mode) || status.st_uid != geteuid()) {
        return std::make_error_code(std::errc::address_in_use);
    }
    auto probe = OpenSocket();
    if (!probe) {
        return probe.GetError();
    }
    // Preserve even a live endpoint created by another implementation that ignores our lock.
    if (connect(probe.GetValue().Get(), reinterpret_cast<const sockaddr*>(&address), length) == 0 ||
        errno != ECONNREFUSED) {
        return std::make_error_code(std::errc::address_in_use);
    }
    struct stat current{};
    if (lstat(path.c_str(), &current) != 0) {
        return errno == ENOENT ? std::error_code{} : PosixError();
    }
    if (!IsSameSocket(current, status)) {
        return std::make_error_code(std::errc::address_in_use);
    }
    return unlink(path.c_str()) == 0 ? std::error_code{} : PosixError();
}

/**
 * @brief Owns a Unix listener, its publication lock, and the identity of its socket file.
 */
struct PosixListener final : NativeListener {
    /**
     * @brief Adopts all resources before making the socket reachable.
     * @param socket Configured, unbound socket.
     * @param lock Held interprocess publication lock.
     * @param path Address to publish.
     */
    PosixListener(Descriptor socket, Descriptor lock, std::filesystem::path path)
        : socket_(std::move(socket)), lock_(std::move(lock)), path_(std::move(path)) {
    }

    /**
     * @brief Closes the socket and removes its path while still holding the publication lock.
     */
    ~PosixListener() override {
        socket_.Reset();
        struct stat current{};
        if (bound_ && lstat(path_.c_str(), &current) == 0 && IsSameSocket(current, identity_)) {
            unlink(path_.c_str());
        }
    }

    /**
     * @brief Accepts and authenticates a local client without blocking the native socket.
     * @param deadline Absolute time limit for accepting.
     * @return Owned stream or an error.
     */
    Result<std::unique_ptr<NativeChannel>> Accept(IoDeadline deadline) override {
        using StreamResult = Result<std::unique_ptr<NativeChannel>>;
        while (!deadline.Error()) {
#if defined(XOS_IPC_ATOMIC_SOCKET_FLAGS)
            Descriptor stream(
                accept4(socket_.Get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
#else
            Descriptor stream(accept(socket_.Get(), nullptr, nullptr));
#endif
            if (stream.Get() >= 0) {
                auto error = ConfigureSocket(stream.Get());
                if (!error) {
                    error = CheckPeer(stream.Get());
                }
                if (error == std::errc::connection_reset || error == std::errc::not_connected) {
                    continue;
                }
                if (error) {
                    return StreamResult::Failure(error);
                }
                return StreamResult::Success(std::make_unique<PosixChannel>(std::move(stream)));
            }
            if (errno == EINTR || errno == ECONNABORTED) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                return StreamResult::Failure(PosixError());
            }
            if (const auto error = Wait(socket_.Get(), POLLIN, deadline)) {
                return StreamResult::Failure(error);
            }
        }
        return StreamResult::Failure(deadline.Error());
    }

    /**
     * @brief Listening socket and lock retained for the lifetime of its published address.
     */
    Descriptor socket_;
    Descriptor lock_;

    /**
     * @brief Published path, recorded inode and ownership flag for cleanup.
     */
    std::filesystem::path path_;
    struct stat           identity_{};
    bool                  bound_ = false;
};

}  // namespace

/**
 * @brief Uses poll's timer to wait without a descriptor and survive incidental signals.
 * @param retryAt Absolute monotonic time of the next attempt.
 */
void WaitBeforeConnectRetry(Common::Deadline retryAt) {
    static_cast<void>(Wait(-1, 0, retryAt));
}

/**
 * @brief Opens a nonblocking Unix stream to a same-user endpoint.
 * @param endpoint Published address.
 * @param deadline Absolute time limit for connection.
 * @return Owned stream or a connection, access or deadline error.
 */
Result<std::unique_ptr<NativeChannel>> ConnectNative(
    const Endpoint& endpoint,
    IoDeadline      deadline) {
    using StreamResult = Result<std::unique_ptr<NativeChannel>>;
    if (const auto error = deadline.Error()) {
        return StreamResult::Failure(error);
    }
    const auto path = ResolvePath(endpoint, false);
    if (!path) {
        return StreamResult::Failure(path.GetError());
    }
    auto stream = OpenSocket();
    if (!stream) {
        return StreamResult::Failure(stream.GetError());
    }
    const auto [address, length] = Address(path.GetValue());
    const auto socket            = stream.GetValue().Get();
    if (connect(socket, reinterpret_cast<const sockaddr*>(&address), length) != 0) {
        if (errno != EINPROGRESS && errno != EINTR) {
            return StreamResult::Failure(PosixError());
        }
        if (const auto error = Wait(socket, POLLOUT, deadline)) {
            return StreamResult::Failure(error);
        }
        int       connectionError = 0;
        socklen_t size            = sizeof(connectionError);
        if (getsockopt(socket, SOL_SOCKET, SO_ERROR, &connectionError, &size) != 0) {
            return StreamResult::Failure(PosixError());
        }
        if (connectionError != 0) {
            return StreamResult::Failure(PosixError(connectionError));
        }
    }
    if (const auto error = CheckPeer(socket)) {
        return StreamResult::Failure(error);
    }
    return StreamResult::Success(std::make_unique<PosixChannel>(std::move(stream).GetValue()));
}

/**
 * @brief Claims an endpoint, recovers any stale address, and starts listening.
 * @param endpoint Application-owned runtime address.
 * @return Owned listener or an error.
 */
Result<std::unique_ptr<NativeListener>> BindNative(const Endpoint& endpoint) {
    using ListenerResult = Result<std::unique_ptr<NativeListener>>;
    auto path            = ResolvePath(endpoint, true);
    if (!path) {
        return ListenerResult::Failure(path.GetError());
    }
    auto lock = LockEndpoint(path.GetValue());
    if (!lock) {
        return ListenerResult::Failure(lock.GetError());
    }
    const auto [address, length] = Address(path.GetValue());
    if (const auto error = ClearStale(path.GetValue(), address, length)) {
        return ListenerResult::Failure(error);
    }
    auto stream = OpenSocket();
    if (!stream) {
        return ListenerResult::Failure(stream.GetError());
    }

    auto listener = std::make_unique<PosixListener>(
        std::move(stream).GetValue(), std::move(lock).GetValue(), std::move(path).GetValue());
    const auto socket = listener->socket_.Get();
    if (bind(socket, reinterpret_cast<const sockaddr*>(&address), length) != 0) {
        return ListenerResult::Failure(PosixError());
    }
    if (lstat(listener->path_.c_str(), &listener->identity_) != 0) {
        return ListenerResult::Failure(PosixError());
    }
    listener->bound_ = true;
    if (listen(socket, kConnectionBacklog) != 0) {
        return ListenerResult::Failure(PosixError());
    }
    return ListenerResult::Success(std::move(listener));
}

}  // namespace Detail
}  // namespace XOS::Ipc

#endif  // defined(XOS_IPC_BACKEND_POSIX)
