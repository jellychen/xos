/**
 * @file socket-platform.h
 * @brief Selects socket declarations for the native transport and its SDK check.
 */

#ifndef XOS_TORRENT_SOCKET_PLATFORM_H
#define XOS_TORRENT_SOCKET_PLATFORM_H

#if defined(_WIN32) && !defined(__CYGWIN__)
#define XOS_TORRENT_WINSOCK
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/types.h>
#include <sys/socket.h>

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>
#endif

#endif  // XOS_TORRENT_SOCKET_PLATFORM_H
