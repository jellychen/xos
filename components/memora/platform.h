/**
 * @file platform.h
 * @brief Selects hosted C++ threads or a cooperative single-thread runtime.
 */

#ifndef COMPONENTS_MEMORA_PLATFORM_H
#define COMPONENTS_MEMORA_PLATFORM_H

#ifndef MEMORA_SINGLE_THREAD
#if !__has_include(<thread>) || !__has_include(<condition_variable>)
#define MEMORA_SINGLE_THREAD 1
#elif defined(__wasm__) && !defined(__wasm_atomics__)
#define MEMORA_SINGLE_THREAD 1
#else
#define MEMORA_SINGLE_THREAD 0
#endif
#endif

// Heap and Thread have different layouts in the two modes.
#if defined(_MSC_VER)
#if MEMORA_SINGLE_THREAD
#pragma detect_mismatch("MEMORA_SINGLE_THREAD", "1")
#else
#pragma detect_mismatch("MEMORA_SINGLE_THREAD", "0")
#endif
#endif

#if MEMORA_SINGLE_THREAD
namespace XOS::Memora::Detail {

/**
 * @brief No shared state exists outside the single host thread.
 */
struct Mutex {
    /**
     * @brief Enters a single-thread critical section.
     */
    void lock() noexcept {
    }

    /**
     * @brief Leaves a single-thread critical section.
     */
    void unlock() noexcept {
    }
};

/**
 * @brief Scoped guard used when the target has no standard mutex implementation.
 */
class Guard {
public:

    /**
     * @brief Marks a region that is serialized by construction.
     * @param mutex Unused host-thread token.
     */
    explicit Guard(Mutex& mutex) noexcept {
        (void)mutex;
    }
};

}
#else
#include <condition_variable>
#include <mutex>
#include <thread>

namespace XOS::Memora::Detail {

/**
 * @brief Standard blocking primitives on hosted threaded systems.
 */
using Mutex = std::mutex;
using Guard = std::lock_guard<Mutex>;

}
#endif

#endif
