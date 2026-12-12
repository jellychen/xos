/**
 * @file thread-model.h
 * @brief Distinguishes standard library support from the ability to launch native workers.
 */

#ifndef XOS_SENSORS_THREAD_MODEL_H
#define XOS_SENSORS_THREAD_MODEL_H

#include <version>

/*
 * A single-threaded standard library can ship <future> without declaring std::promise.
 * Inspect the target library configuration after including a standard header.
 */
#if !__has_include(<thread>) || defined(_LIBCPP_HAS_NO_THREADS) || \
    (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    (defined(__GLIBCXX__) && !defined(_GLIBCXX_HAS_GTHREADS))
#define XOS_SENSORS_NO_THREADS
#endif

#if !__has_include(<future>) || defined(XOS_SENSORS_NO_THREADS)
#define XOS_SENSORS_NO_STD_FUTURE
#endif

/*
 * Browser delivery uses the event loop. Other schedulers need a native thread and
 * exception handling to report worker creation failures safely.
 */
#if defined(__wasi__) || defined(XOS_SENSORS_NO_STD_FUTURE) || \
    (!defined(__cpp_exceptions) && !defined(_CPPUNWIND))
#define XOS_SENSORS_NO_SCHEDULER
#endif

#endif  // XOS_SENSORS_THREAD_MODEL_H
