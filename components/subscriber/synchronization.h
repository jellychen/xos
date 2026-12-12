/**
 * @file synchronization.h
 * @brief Selects registry and token locks for the target's memory model.
 */

#ifndef XOS_SUBSCRIBER_SYNCHRONIZATION_H
#define XOS_SUBSCRIBER_SYNCHRONIZATION_H

#if (defined(__wasi__) || defined(__EMSCRIPTEN__)) && !defined(__wasm_atomics__) && \
    !defined(__wasm_shared_memory__) && !defined(__EMSCRIPTEN_PTHREADS__) && !defined(_REENTRANT)
#define XOS_SUBSCRIBER_SINGLE_THREAD_WASM
#else
#include <mutex>
#endif

namespace XOS::Subscriber::Detail {

#if defined(XOS_SUBSCRIBER_SINGLE_THREAD_WASM)
/**
 * @brief A private WebAssembly memory cannot be accessed by concurrent workers.
 */
struct Mutex {};

/**
 * @brief Preserve the same critical sections on single-threaded WebAssembly without pthreads.
 */
class Lock final {
public:

    /**
     * @brief Enter a registry or token operation on the sole execution thread.
     */
    explicit Lock(Mutex&) noexcept {
    }

    /**
     * @brief Enter a token transfer on the sole execution thread.
     */
    Lock(Mutex&, Mutex&) noexcept {
    }
};

using PairLock = Lock;
#else
using Mutex    = std::mutex;
using Lock     = std::lock_guard<Mutex>;
using PairLock = std::scoped_lock<Mutex, Mutex>;
#endif

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_SYNCHRONIZATION_H
