/**
 * @file thread-model.h
 * @brief Selects synchronization and blocking support for the target C++ runtime.
 */

#ifndef XOS_LOCATION_THREAD_MODEL_H
#define XOS_LOCATION_THREAD_MODEL_H

#include <version>

/**
 * @brief Whether native workers and browser pthreads can share a request or a position feed.
 */
#if defined(__wasi__) || (defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)) ||       \
    defined(_LIBCPP_HAS_NO_THREADS) || (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    (defined(__GLIBCXX__) && !defined(_GLIBCXX_HAS_GTHREADS)) || !__has_include(<thread>) || \
    !__has_include(<mutex>) || !__has_include(<condition_variable>)
#define XOS_LOCATION_HAS_THREADS 0
#else
#define XOS_LOCATION_HAS_THREADS 1
#endif

/**
 * @brief Whether waiting for another thread can make progress without blocking an event loop.
 */
#if XOS_LOCATION_HAS_THREADS && !defined(__EMSCRIPTEN__)
#define XOS_LOCATION_CAN_WAIT 1
#else
#define XOS_LOCATION_CAN_WAIT 0
#endif

#endif  // XOS_LOCATION_THREAD_MODEL_H
