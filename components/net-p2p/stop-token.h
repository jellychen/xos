/**
 * @file stop-token.h
 * @brief Selects cancellation types for SDKs with and without C++20 stop tokens.
 */

#ifndef XOS_NET_P2P_STOP_TOKEN_H
#define XOS_NET_P2P_STOP_TOKEN_H

#include <version>

#if defined(_LIBCPP_HAS_NO_THREADS) || (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    !__has_include(<thread>) || !__has_include(<mutex>)
#define XOS_NET_P2P_NO_THREADS 1

namespace XOS::NetP2p {

/**
 * @brief Keeps default arguments available on threadless, transport-free targets.
 */
struct StopToken {};

}  // namespace XOS::NetP2p

#else
#include "common/thread/stop-token.h"

namespace XOS::NetP2p {

/**
 * @brief Uses the standard cancellation ABI when the target SDK provides it.
 */
using Common::StopSource;
using Common::StopToken;

}  // namespace XOS::NetP2p
#endif

#endif  // XOS_NET_P2P_STOP_TOKEN_H
