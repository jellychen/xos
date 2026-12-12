/**
 * @file socket-platform.h
 * @brief Selects platform socket types and declares shared adapter operations.
 */

#ifndef XOS_MEMBERLIST_BACKEND_SOCKET_PLATFORM_H
#define XOS_MEMBERLIST_BACKEND_SOCKET_PLATFORM_H

#include "../address.h"

#if defined(_WIN32) && !defined(__CYGWIN__)
#define XOS_MEMBERLIST_WINSOCK 1
#include "windows/socket-platform.h"
#else
#include "posix/socket-platform.h"
#endif

#include <system_error>

namespace XOS::Memberlist::Detail {

/**
 * @brief Initializes platform networking.
 * @return Zero on success or the native socket error.
 */
std::error_code StartSockets();

/**
 * @brief Closes a native socket.
 * @param handle Open socket descriptor.
 */
void CloseSocket(SocketHandle handle) noexcept;

/**
 * @brief Enables nonblocking I/O and disables SIGPIPE where applicable.
 * @param handle Open socket descriptor.
 * @return True on success.
 */
bool MakeNonBlocking(SocketHandle handle);

/**
 * @brief Returns the error code for the latest native socket call.
 * @return Platform error code.
 */
std::error_code SocketError();

/**
 * @brief Classifies errors that allow an operation to be retried.
 * @param error Last socket error.
 * @return True if connect or I/O can continue on a later poll.
 */
bool IsPending(const std::error_code& error);

/**
 * @brief Selects a local IP to advertise when binding a wildcard.
 * @param size Address family size, four for IPv4 or sixteen for IPv6.
 * @return Non-wildcard address with no assigned port.
 */
Address FindLocalAddress(std::uint8_t size);

}

#endif
