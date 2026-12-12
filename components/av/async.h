/**
 * @file async.h
 * @brief Keep synchronous AV operations available on C++ runtimes without threads.
 */

#ifndef XOS_AV_ASYNC_H
#define XOS_AV_ASYNC_H

#include <version>

/**
 * @brief Whether this runtime exposes futures and cooperative cancellation.
 */
#if defined(XOS_AV_SYNC_ONLY) || defined(__wasi__) || defined(__EMSCRIPTEN__) ||                 \
    defined(_LIBCPP_HAS_NO_THREADS) || (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    !__has_include(<future>)
#define XOS_AV_HAS_ASYNC 0
#else
#define XOS_AV_HAS_ASYNC 1
#include "common/thread/stop-token.h"

#include <future>
#endif

#endif
