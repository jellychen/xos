/**
 * @file backend-config.h
 * @brief Selects the native implementation when the target and SDK support it.
 */

#ifndef XOS_NET_P2P_BACKEND_CONFIG_H
#define XOS_NET_P2P_BACKEND_CONFIG_H

#if defined(XOS_NET_P2P_NATIVE)
#include <openssl/opensslv.h>
#include <openssl/opensslconf.h>
#if OPENSSL_VERSION_NUMBER >= 0x30600000L && !defined(OPENSSL_NO_QUIC) && !defined(OPENSSL_NO_SOCK)
#define XOS_NET_P2P_HAS_QUIC 1
#endif
#endif

#endif
