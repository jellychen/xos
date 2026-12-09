/**
 * @file thread-model.h
 * @brief Identifies WebAssembly builds that run without C++ threads.
 */

#ifndef XOS_XCOM_THREAD_MODEL_H
#define XOS_XCOM_THREAD_MODEL_H

#if (defined(__wasi__) || defined(__EMSCRIPTEN__)) && !defined(__wasm_threads__) && \
    !defined(__wasm_atomics__) && !defined(__EMSCRIPTEN_PTHREADS__)
#define XCOM_SINGLE_THREADED 1
#else
#define XCOM_SINGLE_THREADED 0
#endif

#endif  // XOS_XCOM_THREAD_MODEL_H
