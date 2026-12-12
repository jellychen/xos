/**
 * @file backend-config.h
 * @brief Selects the native implementation when the target and SDK support it.
 */

#ifndef XOS_NET_P2P_BACKEND_CONFIG_H
#define XOS_NET_P2P_BACKEND_CONFIG_H

#if defined(XOS_NET_P2P_NATIVE) && !defined(__EMSCRIPTEN__) && !defined(__wasi__) && \
    (defined(__cpp_exceptions) || defined(_CPPUNWIND)) && __has_include(<openssl/quic.h>) && \
    __has_include(<openssl/opensslv.h>) && __has_include(<openssl/opensslconf.h>)
#include "stop-token.h"

#include <openssl/opensslv.h>
#include <openssl/opensslconf.h>

#if OPENSSL_VERSION_NUMBER >= 0x30600000L && !defined(OPENSSL_NO_QUIC) &&                   \
    !defined(OPENSSL_NO_SOCK) && !defined(OPENSSL_NO_DGRAM) && !defined(OPENSSL_NO_EC) &&   \
    !defined(OPENSSL_NO_TLS1_3) && !defined(OPENSSL_NO_RPK) && !defined(OPENSSL_NO_DANE) && \
    !defined(XOS_NET_P2P_NO_THREADS)
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__)
#if __has_include(<winsock2.h>) && __has_include(<ws2tcpip.h>) && __has_include(<mswsock.h>)
#define XOS_NET_P2P_WINSOCK 1
#define XOS_NET_P2P_HAS_QUIC 1
#endif
#elif __has_include(<sys/socket.h>) && __has_include(<netinet/in.h>) && \
    __has_include(<arpa/inet.h>) && __has_include(<poll.h>) && __has_include(<sys/time.h>) && \
    __has_include(<fcntl.h>) && __has_include(<unistd.h>)
#define XOS_NET_P2P_HAS_QUIC 1
#endif
#endif
#endif

#endif  // XOS_NET_P2P_BACKEND_CONFIG_H
