/**
 * @file thread-model.h
 * @brief Selects single-threaded execution for targets with no thread runtime.
 */

#ifndef XOS_XCOM_THREAD_MODEL_H
#define XOS_XCOM_THREAD_MODEL_H

#include <cstddef>

#ifndef XCOM_SINGLE_THREADED
#if defined(_LIBCPP_HAS_NO_THREADS) || (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    ((defined(__wasi__) || defined(__EMSCRIPTEN__)) && !defined(__wasm_threads__) &&             \
     !defined(__wasm_atomics__) && !defined(__EMSCRIPTEN_PTHREADS__))
#define XCOM_SINGLE_THREADED 1
#else
#define XCOM_SINGLE_THREADED 0
#endif
#endif

#endif  // XOS_XCOM_THREAD_MODEL_H
