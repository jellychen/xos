/**
 * @file class-entry.h
 * @brief Stores the lifetime, aliases and service state of a registered factory.
 */

#ifndef XOS_XCOM_CLASS_ENTRY_H
#define XOS_XCOM_CLASS_ENTRY_H

#include "registry-sync.h"
#include "registry.h"

#include <atomic>
#include <vector>

#if !XCOM_SINGLE_THREADED
#include <condition_variable>
#endif

namespace XOS::Xcom::Detail {

struct ServiceThread;

/**
 * @brief Represents a published class kept alive by registry entries and acquired lookups.
 */
struct ClassEntry {
    /**
     * @brief Immutable registered class ID.
     */
    Id id_{};

    /**
     * @brief Registered aliases whose storage backs the contract index.
     */
    std::vector<std::string> contracts_;

    /**
     * @brief Factory for the requested interface.
     */
    XComFactory create_ = nullptr;

    /**
     * @brief Loader reference retained while the factory may be called.
     */
    std::shared_ptr<ModuleImage> image_;

    /**
     * @brief Cached canonical service, immutable after successful construction.
     */
    XComPtr<> service_;

    /**
     * @brief Publishes the immutable cached service to readers on the warm path.
     */
    std::atomic<bool> service_ready_{false};

#if XCOM_SINGLE_THREADED
    /**
     * @brief True while the service's constructor is active on the sole thread.
     */
    bool building_ = false;
#else
    /**
     * @brief Active builder owned by the construction thread and guarded by the service mutex.
     */
    ServiceThread* builder_ = nullptr;

    /**
     * @brief Wakes callers waiting for this service's current construction attempt.
     */
    std::condition_variable changed_;
#endif
};

}  // namespace XOS::Xcom::Detail

#endif  // XOS_XCOM_CLASS_ENTRY_H
