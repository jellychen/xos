/**
 * @file registry-sync.h
 * @brief Selects synchronization primitives for the target's C++ threading model.
 */

#ifndef XOS_XCOM_REGISTRY_SYNC_H
#define XOS_XCOM_REGISTRY_SYNC_H

#include "thread-model.h"

#if !XCOM_SINGLE_THREADED
#include <mutex>
#endif

namespace XOS::Xcom::Detail {

#if XCOM_SINGLE_THREADED

/**
 * @brief Holds the registry's lock scope on a target that cannot run multiple threads.
 */
class RegistryLock final {
public:

    /**
     * @brief Enter the single-threaded registry state.
     * @param token Placeholder used to share lock sites with threaded builds.
     */
    explicit RegistryLock(int& /* token */) noexcept {
    }

    /**
     * @brief End the current registry lock scope before calling a component.
     */
    void unlock() noexcept {
    }

    /**
     * @brief Restore the registry lock scope after calling a component.
     */
    void lock() noexcept {
    }
};

#else

/**
 * @brief Represents one releasable hold on the threaded registry lock.
 */
using RegistryLock = std::unique_lock<std::mutex>;

#endif

}  // namespace XOS::Xcom::Detail

#endif  // XOS_XCOM_REGISTRY_SYNC_H
