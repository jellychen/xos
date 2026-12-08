/**
 * @file socket-platform.h
 * @brief WinSock types for the shared native memberlist transport.
 */

#ifndef XOS_MEMBERLIST_BACKEND_WINDOWS_SOCKET_PLATFORM_H
#define XOS_MEMBERLIST_BACKEND_WINDOWS_SOCKET_PLATFORM_H

#include <winsock2.h>
#include <ws2tcpip.h>

namespace XOS::Memberlist::Detail {

/**
 * @brief Native socket and address-length types.
 */
using SocketHandle = SOCKET;
using SocketLength = int;

/**
 * @brief WinSock's invalid socket value.
 */
inline constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;

}

#endif
