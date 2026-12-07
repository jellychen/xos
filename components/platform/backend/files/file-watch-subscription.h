/**
 * @file file-watch-subscription.h
 * @brief Owns a cancellable filesystem subscription.
 */

#ifndef NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_SUBSCRIPTION_H
#define NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_SUBSCRIPTION_H

#include "../api.h"

#include <chrono>
#include <memory>

namespace XOS::Platform {

/**
 * @brief Move-only handle that controls delivery of filesystem changes.
 */
class FileWatchSubscription final {
public:

    /**
     * @brief Cancels observation and releases the handle.
     */
    NXR_PLATFORM_API ~FileWatchSubscription();

    /**
     * @brief Transfers ownership of a filesystem subscription.
     * @param other Handle to transfer.
     */
    NXR_PLATFORM_API FileWatchSubscription(FileWatchSubscription&& other) noexcept;

    /**
     * @brief Cancels this subscription before taking ownership of another.
     * @param other Handle to transfer.
     * @return The destination handle.
     */
    NXR_PLATFORM_API FileWatchSubscription& operator=(FileWatchSubscription&& other) noexcept;

    /**
     * @brief Stops delivery and waits for the worker to release its native resources.
     * @details Cancellation from a backend callback or capture destructor requests shutdown
     * and leaves cleanup to the worker.
     * Concurrent calls to Cancel are allowed. Moving or destroying the handle requires exclusive
     * access. An external caller waits for any active callback and filesystem operation to finish.
     */
    NXR_PLATFORM_API void Cancel() noexcept;

    /**
     * @brief Requests cancellation and checks whether the watch has released its resources.
     * @param timeout Maximum time to wait on an external thread in milliseconds. A nonpositive
     * value checks progress immediately. Use milliseconds::max() to wait without a deadline.
     * @return True when the native registration and callback captures have been released or the
     * handle is empty. False means cancellation is still in progress and can be checked again.
     * @details Backend callbacks and capture destructors request cancellation without waiting.
     * Concurrent cancellation calls are allowed. Moving or destroying the handle requires
     * exclusive access and may wait for cleanup.
     */
    [[nodiscard]] NXR_PLATFORM_API bool CancelAndWait(std::chrono::milliseconds timeout) noexcept;

private:

    friend class Backend;
    struct State;

    /**
     * @brief Shares cancellation state with the filesystem worker.
     * @param state State owned by the handle and its worker.
     */
    explicit FileWatchSubscription(std::shared_ptr<State> state);

    /**
     * @brief Remains alive until the handle and worker have both released it.
     */
    std::shared_ptr<State> state_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_SUBSCRIPTION_H
