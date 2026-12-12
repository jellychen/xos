/**
 * @file runtime-mutex.h
 * @brief Selects the native C++ lock for code shared with single-threaded WASI.
 */

#ifndef COMMON_SYNCHRONIZATION_RUNTIME_MUTEX_H
#define COMMON_SYNCHRONIZATION_RUNTIME_MUTEX_H

#include <mutex>

namespace XOS::Common::Detail {

#if defined(__wasi__) && !defined(__wasm_atomics__)
/**
 * @brief Supplies the BasicLockable contract when the WASI runtime has no shared memory.
 * @details Instances cannot be shared with another thread in this configuration.
 */
class RuntimeMutex final {
public:

    /**
     * @brief Enter a section already exclusive to the current WebAssembly instance.
     */
    void lock() noexcept {}

    /**
     * @brief Leave the exclusive section without a host synchronization call.
     */
    void unlock() noexcept {}
};
#else
/**
 * @brief Serialize shared state when the target supports native threads.
 */
using RuntimeMutex = std::mutex;
#endif

}  // namespace XOS::Common::Detail

#endif  // COMMON_SYNCHRONIZATION_RUNTIME_MUTEX_H
