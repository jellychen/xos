/**
 * @file socket.h
 * @brief POSIX local and Internet socket operations provided by the MiniOS runtime.
 */

#ifndef MINIOS_USER_SYS_SOCKET_H
#define MINIOS_USER_SYS_SOCKET_H

#include "user/include/features.h"

#include "user/include/sys/types.h"
#include "user/include/sys/linger.h"
#include "user/include/sys/socket-storage.h"
#include "user/include/sys/message.h"

#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_LOCAL AF_UNIX
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_LOCAL
#define AF_INET 2
#define AF_INET6 10
#define SOMAXCONN 4096
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_DONTROUTE 5
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_OOBINLINE 10
#define SO_LINGER 13
#define SO_RCVLOWAT 18
#define SO_SNDLOWAT 19
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_ACCEPTCONN 30
#define SO_PROTOCOL 38
#define SO_DOMAIN 39
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC 0x80000
#define SOCK_CLOFORK 0x1000000
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_SEQPACKET 5
#define MSG_OOB 1
#define MSG_PEEK 2
#define MSG_DONTROUTE 4
#define MSG_EOR 0x80
#define MSG_WAITALL 0x100
#define MSG_TRUNC 0x20
#define MSG_NOSIGNAL 0x4000
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_DONTWAIT 0x40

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
} __attribute__((__may_alias__));

MINIOS_POSIX_BEGIN

/**
 * @brief Sends an exact range from a synced packed file to an external IPv4 UDP peer.
 * @param socket Output datagram descriptor.
 * @param input Readable ordinary file.
 * @param offset Explicit position, leaving the shared file offset intact.
 * @param length Payload size between 1 and 1024 bytes.
 * @param destination Peer IPv4 socket address.
 * @param size Address length.
 * @return Payload bytes or -1 with errno set. Retry EAGAIN after neighbor discovery.
 */
ssize_t minios_sendfileto(
    int                    socket,
    int                    input,
    off_t                  offset,
    size_t                 length,
    const struct sockaddr* destination,
    socklen_t              size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sends payload vectors with optional SCM_RIGHTS on local sockets.
 * @param fd Connected endpoint.
 * @param message User message and ancillary records.
 * @param flags Per-operation send flags.
 * @return Payload count or -1 with errno set.
 */
ssize_t sendmsg(int fd, const struct msghdr* message, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Receives a message and installs descriptors transferred on local sockets.
 * @param fd Connected endpoint.
 * @param message User buffers and receive status.
 * @param flags Per-operation flags including MSG_CMSG_CLOEXEC and MSG_CMSG_CLOFORK.
 * @return Payload count or -1 with errno set.
 */
ssize_t recvmsg(int fd, struct msghdr* message, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Accepts a connection with atomic descriptor flags.
 * @param fd Local or Internet listener.
 * @param address Optional peer address.
 * @param length Address capacity and actual size.
 * @param flags Combination of SOCK_NONBLOCK, SOCK_CLOEXEC and SOCK_CLOFORK.
 * @return Descriptor or -1 with errno set.
 */
int accept4(int fd, struct sockaddr* address, socklen_t* length, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates connected, unnamed local sockets.
 * @param domain AF_UNIX or AF_LOCAL.
 * @param type Stream, datagram or sequenced packet type and optional creation flags.
 * @param protocol Zero for the default local transport.
 * @param pair Receives two descriptors only when both endpoints are ready.
 * @return Zero on success or -1 with errno set.
 */
int socketpair(int domain, int type, int protocol, int pair[2]) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens a local or Internet socket.
 * @param domain AF_UNIX, AF_INET or AF_INET6.
 * @param type Transport type and optional creation flags.
 * @param protocol Zero or the matching transport protocol.
 * @return Descriptor or -1 with errno set.
 */
int socket(int domain, int type, int protocol) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attaches a local address to a socket.
 * @param fd Socket descriptor.
 * @param address Local or Internet address.
 * @param length Size of the supplied address.
 * @return Zero or -1 with errno set.
 */
int bind(int fd, const struct sockaddr* address, socklen_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Connects a local or Internet stream to an endpoint.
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
 * @param flags Zero or MSG_DONTWAIT, with MSG_NOSIGNAL supported for local sends.
 * @return Actual byte count or -1 with errno set.
 */
ssize_t send(int fd, const void* buffer, size_t length, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Receives available bytes from a connected stream.
 * @param fd Connected stream descriptor.
 * @param buffer Writable destination.
 * @param length Destination capacity in bytes.
 * @param flags MSG_DONTWAIT, MSG_PEEK, MSG_WAITALL or record MSG_TRUNC.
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
 * @brief Receives a datagram or stream bytes with an optional source address.
 * @param fd Socket descriptor.
 * @param buffer Writable payload destination.
 * @param length Buffer capacity in bytes.
 * @param flags Receive flags including MSG_WAITALL for streams.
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
