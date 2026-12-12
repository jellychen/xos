/**
 * @file socket.h
 * @brief POSIX IPv4 socket operations provided by the MiniOS runtime.
 */

#ifndef MINIOS_USER_SYS_SOCKET_H
#define MINIOS_USER_SYS_SOCKET_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define AF_INET 2
#define AF_INET6 10
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC 0x80000
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_DONTWAIT 0x40

typedef unsigned short sa_family_t;

/**
 * @brief POSIX generic address used by the socket entry points.
 */
struct sockaddr {
    /**
     * @brief Address family.
     */
    sa_family_t sa_family;
    /**
     * @brief Protocol-specific address bytes.
     */
    char sa_data[14];
};

MINIOS_POSIX_BEGIN

/**
 * @brief Opens an IPv4 stream or datagram socket.
 * @param domain AF_INET.
 * @param type SOCK_STREAM or SOCK_DGRAM.
 * @param protocol Zero or the matching transport protocol.
 * @return Descriptor or -1 with errno set.
 */
int socket(int domain, int type, int protocol) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attaches a local address to a socket.
 * @param fd Socket descriptor.
 * @param address IPv4 address in sockaddr_in form.
 * @param length Size of the supplied address.
 * @return Zero or -1 with errno set.
 */
int bind(int fd, const struct sockaddr* address, socklen_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Connects an IPv4 stream socket to an endpoint.
 * @param fd Stream descriptor.
 * @param address Remote socket address.
 * @param length Supplied address size in bytes.
 * @return Zero or -1 with errno set.
 */
int connect(int fd, const struct sockaddr* address, socklen_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Enables incoming connections on a stream.
 * @param fd Stream descriptor.
 * @param backlog Requested limit for pending connections.
 * @return Zero or -1 with errno set.
 */
int listen(int fd, int backlog) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Accepts a queued connection, blocking until a connection is ready.
 * @param fd Listening stream descriptor.
 * @param address Optional writable peer address.
 * @param length Supplied capacity and returned peer address size.
 * @return Connected descriptor or -1 with errno set.
 */
int accept(int fd, struct sockaddr* address, socklen_t* length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sends bytes through a connected stream.
 * @param fd Connected stream descriptor.
 * @param buffer Borrowed readable bytes.
 * @param length Requested byte count.
 * @param flags Zero or MSG_DONTWAIT.
 * @return Actual byte count or -1 with errno set.
 */
ssize_t send(int fd, const void* buffer, size_t length, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Receives available bytes from a connected stream.
 * @param fd Connected stream descriptor.
 * @param buffer Writable destination.
 * @param length Destination capacity in bytes.
 * @param flags Zero or MSG_DONTWAIT.
 * @return Copied byte count, zero at EOF or -1 with errno set.
 */
ssize_t recv(int fd, void* buffer, size_t length, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sets a supported socket option.
 * @param fd Socket descriptor.
 * @param level Socket option protocol level.
 * @param option Option identifier.
 * @param value Readable option data.
 * @param length Option data byte count.
 * @return Zero or -1 with errno set.
 */
int setsockopt(int fd, int level, int option, const void* value, socklen_t length)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a supported integer socket option.
 * @param fd Socket descriptor.
 * @param level Socket option protocol level.
 * @param option Option identifier.
 * @param value Writable option bytes.
 * @param length Supplied capacity and copied byte count.
 * @return Zero or -1 with errno set.
 */
int getsockopt(int fd, int level, int option, void* value, socklen_t* length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the local address bound to a socket.
 * @param fd Socket descriptor.
 * @param address Writable socket address.
 * @param length Supplied capacity and actual address size.
 * @return Zero or -1 with errno set.
 */
int getsockname(int fd, struct sockaddr* address, socklen_t* length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the address of a connected peer.
 * @param fd Connected socket descriptor.
 * @param address Writable socket address.
 * @param length Supplied capacity and actual address size.
 * @return Zero or -1 with errno set.
 */
int getpeername(int fd, struct sockaddr* address, socklen_t* length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes one or both directions of a stream while retaining the descriptor.
 * @param fd Connected stream descriptor.
 * @param how SHUT_RD, SHUT_WR or SHUT_RDWR.
 * @return Zero or -1 with errno set.
 */
int shutdown(int fd, int how) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Transmits one UDP datagram.
 * @param fd Datagram socket descriptor.
 * @param buffer Borrowed readable payload.
 * @param length Payload length in bytes.
 * @param flags Zero or MSG_DONTWAIT.
 * @param address Destination address.
 * @param addressLength Length of the supplied address.
 * @return Sent byte count or -1 with errno set.
 */
ssize_t sendto(
    int                    fd,
    const void*            buffer,
    size_t                 length,
    int                    flags,
    const struct sockaddr* address,
    socklen_t              addressLength) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Receives the next UDP datagram.
 * @param fd Datagram socket descriptor.
 * @param buffer Writable payload destination.
 * @param length Buffer capacity in bytes.
 * @param flags Zero or MSG_DONTWAIT.
 * @param address Optional source address destination.
 * @param addressLength Capacity on input and actual source size on return when address is set.
 * @return Copied bytes or -1 with errno set.
 */
ssize_t recvfrom(
    int              fd,
    void*            buffer,
    size_t           length,
    int              flags,
    struct sockaddr* address,
    socklen_t*       addressLength) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
