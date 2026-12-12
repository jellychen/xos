/**
 * @file socket-platform.h
 * @brief POSIX socket types for the shared native memberlist transport.
 */

#ifndef XOS_MEMBERLIST_BACKEND_POSIX_SOCKET_PLATFORM_H
#define XOS_MEMBERLIST_BACKEND_POSIX_SOCKET_PLATFORM_H

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace XOS::Memberlist::Detail {

/**
 * @brief Native socket and address-length types.
 */
using SocketHandle = int;
using SocketLength = socklen_t;

/**
 * @brief Sentinel for an unopened POSIX descriptor.
 */
inline constexpr SocketHandle kInvalidSocket = -1;

}

#endif
