/**
 * @file socket.cc
 * @brief Native socket calls with a six-word request for three-register ports.
 */

#include "user/include/sys/socket.h"

#include "user/include/errno.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

namespace {

using XOS::MiniOS::Abi::Syscall;

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Keeps the complete argument snapshot alive across scheduler restarts.
 * @param call Socket operation.
 * @param first Descriptor or family.
 * @param second Buffer, socket type or option level.
 * @param third Length, protocol, flags or output address.
 * @param fourth Transfer flags, option pointer or descriptor pair.
 * @param fifth Peer address or option length.
 * @param sixth Address size or size pointer.
 * @return Raw native result, including negative errors.
 */
intptr_t Invoke(
    Syscall   call,
    uintptr_t first,
    uintptr_t second,
    uintptr_t third  = 0,
    uintptr_t fourth = 0,
    uintptr_t fifth  = 0,
    uintptr_t sixth  = 0) noexcept {
    const uintptr_t words[]{first, second, third, fourth, fifth, sixth};
    return XOS::MiniOS::User::InvokeForeground(call, reinterpret_cast<uintptr_t>(words), 0, 0);
}
#else
using XOS::MiniOS::User::Invoke;
#endif

/**
 * @brief Converts a native socket result into a POSIX result.
 * @param value Number of bytes, descriptor, status or negative errno.
 * @return Nonnegative result or minus one with thread-local errno set.
 */
intptr_t PosixResult(intptr_t value) noexcept {
    if (value < 0) {
        errno = static_cast<int>(-value);
        return -1;
    }
    return value;
}

}  // namespace

/**
 * @brief Opens a POSIX socket descriptor in the calling process.
 * @param domain Socket address family.
 * @param type Socket type.
 * @param protocol Transport protocol number.
 * @return Descriptor or -1 with errno set.
 */
extern "C" int socket(int domain, int type, int protocol) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SOCKET, domain, type, protocol)));
}

#if MINIOS_MODULE_local_sockets
/**
 * @brief Creates two local endpoints in one descriptor transaction.
 * @param domain Local address family.
 * @param type Communication semantics and descriptor creation flags.
 * @param protocol Default transport selector.
 * @param pair Writable array of two descriptor numbers.
 * @return Zero or -1 with errno set.
 */
extern "C" int socketpair(int domain, int type, int protocol, int pair[2]) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::SOCKETPAIR, domain, type, protocol, reinterpret_cast<uintptr_t>(pair))));
}
#endif

/**
 * @brief Binds an open socket to a local address.
 * @param fd Socket descriptor.
 * @param address Local sockaddr.
 * @param length Address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int bind(int fd, const sockaddr* address, socklen_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::BIND, fd, reinterpret_cast<uintptr_t>(address), length)));
}

/**
 * @brief Sends one message to its destination.
 * @param fd Socket descriptor.
 * @param buffer Borrowed payload bytes.
 * @param length Payload length.
 * @param flags Send flags.
 * @param address Remote address.
 * @param addressLength Supplied address length.
 * @return Sent payload size or -1 with errno set.
 */
extern "C" ssize_t sendto(
    int             fd,
    const void*     buffer,
    size_t          length,
    int             flags,
    const sockaddr* address,
    socklen_t       addressLength) noexcept {
    return PosixResult(Invoke(
        Syscall::SENDTO,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        length,
        flags,
        reinterpret_cast<uintptr_t>(address),
        addressLength));
}

/**
 * @brief Waits for and copies one message and optional source address.
 * @param fd Socket descriptor.
 * @param buffer Writable receive buffer.
 * @param length Buffer length.
 * @param flags Receive flags.
 * @param address Optional source address.
 * @param addressLength Optional source address size input and output.
 * @return Bytes copied or -1 with errno set.
 */
extern "C" ssize_t recvfrom(
    int        fd,
    void*      buffer,
    size_t     length,
    int        flags,
    sockaddr*  address,
    socklen_t* addressLength) noexcept {
    return PosixResult(Invoke(
        Syscall::RECVFROM,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        length,
        flags,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(addressLength)));
}

/**
 * @brief Performs an active open against a peer address.
 * @param fd Stream descriptor.
 * @param address Remote socket address.
 * @param length Size of the address.
 * @return Zero or -1 with errno set.
 */
extern "C" int connect(int fd, const sockaddr* address, socklen_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::CONNECT, fd, reinterpret_cast<uintptr_t>(address), length)));
}

/**
 * @brief Marks a stream socket as listening.
 * @param fd Stream descriptor.
 * @param backlog Requested pending connection count.
 * @return Zero or -1 with errno set.
 */
extern "C" int listen(int fd, int backlog) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::LISTEN, fd, backlog)));
}

/**
 * @brief Accepts an established child and optionally writes its peer address.
 * @param fd Listening stream.
 * @param address Optional writable peer address.
 * @param length Optional address size input and output.
 * @return New descriptor or -1 with errno set.
 */
extern "C" int accept(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::ACCEPT,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Accepts a local socket with flags applied before publication.
 * @param fd Listening endpoint.
 * @param address Optional peer address.
 * @param length Address capacity and actual length.
 * @param flags New descriptor flags.
 * @return Descriptor or -1 with errno set.
 */
extern "C" int accept4(int fd, sockaddr* address, socklen_t* length, int flags) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::ACCEPT4,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length),
        flags)));
}

/**
 * @brief Sends payload and control data in one operation.
 * @param fd Socket descriptor.
 * @param message Borrowed message.
 * @param flags Send flags.
 * @return Payload count or -1 with errno set.
 */
extern "C" ssize_t sendmsg(int fd, const msghdr* message, int flags) noexcept {
    return PosixResult(Invoke(Syscall::SENDMSG, fd, reinterpret_cast<uintptr_t>(message), flags));
}

/**
 * @brief Receives payload and control data in one operation.
 * @param fd Socket descriptor.
 * @param message Writable message.
 * @param flags Receive flags.
 * @return Payload count or -1 with errno set.
 */
extern "C" ssize_t recvmsg(int fd, msghdr* message, int flags) noexcept {
    return PosixResult(Invoke(Syscall::RECVMSG, fd, reinterpret_cast<uintptr_t>(message), flags));
}

/**
 * @brief Sends through a connected stream.
 * @param fd Stream descriptor.
 * @param buffer Borrowed bytes.
 * @param length Size in bytes.
 * @param flags Applicable send flags.
 * @return Bytes staged or -1 with errno set.
 */
extern "C" ssize_t send(int fd, const void* buffer, size_t length, int flags) noexcept {
    return PosixResult(
        Invoke(Syscall::SEND, fd, reinterpret_cast<uintptr_t>(buffer), length, flags));
}

/**
 * @brief Reads available stream bytes into caller-owned memory.
 * @param fd Stream descriptor.
 * @param buffer Writable destination.
 * @param length Available bytes in buffer.
 * @param flags Applicable receive flags.
 * @return Byte count, EOF or -1 with errno set.
 */
extern "C" ssize_t recv(int fd, void* buffer, size_t length, int flags) noexcept {
    return PosixResult(
        Invoke(Syscall::RECV, fd, reinterpret_cast<uintptr_t>(buffer), length, flags));
}

/**
 * @brief Closes one or both directions of a connected stream.
 * @param fd Stream descriptor.
 * @param how Requested shutdown direction.
 * @return Zero or -1 with errno set.
 */
extern "C" int shutdown(int fd, int how) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SHUTDOWN, fd, how)));
}

/**
 * @brief Applies a socket option at the requested protocol level.
 * @param fd Socket descriptor.
 * @param level Socket option level.
 * @param option Option identifier.
 * @param value Borrowed option data.
 * @param length Number of option bytes.
 * @return Zero or -1 with errno set.
 */
extern "C" int
setsockopt(int fd, int level, int option, const void* value, socklen_t length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SETSOCKOPT, fd, level, option, reinterpret_cast<uintptr_t>(value), length)));
}

/**
 * @brief Reads one socket option into a caller-owned buffer.
 * @param fd Socket descriptor.
 * @param level Socket option protocol level.
 * @param option Option identifier.
 * @param value Writable option bytes.
 * @param length Supplied capacity and returned byte count.
 * @return Zero or -1 with errno set.
 */
extern "C" int getsockopt(int fd, int level, int option, void* value, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETSOCKOPT,
        fd,
        level,
        option,
        reinterpret_cast<uintptr_t>(value),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Reads the local address of the socket.
 * @param fd Socket descriptor.
 * @param address Writable socket address.
 * @param length Supplied capacity and actual socket address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int getsockname(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETSOCKNAME,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Returns the address of the connected peer.
 * @param fd Connected socket descriptor.
 * @param address Writable peer address.
 * @param length Supplied capacity and actual peer address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int getpeername(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETPEERNAME,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}
