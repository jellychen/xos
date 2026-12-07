/**
 * @file status-subscription.h
 * @brief Owns a cancellable status subscription worker.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_STATUS_SUBSCRIPTION_H
#define NXR_PLATFORM_BACKEND_STATUS_STATUS_SUBSCRIPTION_H

#include "../api.h"

#include <chrono>
#include <memory>

namespace XOS::Platform {

/**
 * @brief Move-only handle controlling status delivery.
 */
class StatusSubscription final {
public:

    /**
     * @brief Cancels delivery and releases the client-owned handle.
     */
    NXR_PLATFORM_API ~StatusSubscription();

    /**
     * @brief Transfers an active subscription handle.
     * @param other Handle to move.
     */
    NXR_PLATFORM_API StatusSubscription(StatusSubscription&& other) noexcept;

    /**
     * @brief Cancels this handle and takes ownership of another.
     * @param other Handle to move.
     * @return The destination handle.
     */
    NXR_PLATFORM_API StatusSubscription& operator=(StatusSubscription&& other) noexcept;

    /**
     * @brief Stops new callbacks and releases application callback captures.
     * @details Concurrent cancellation calls may share one handle. Moving or destroying the
     * handle requires exclusive access. An external caller waits for an active callback to
     * return. Cancellation from a backend callback or capture destructor can finish before the
     * cancelled callback drains. A native operation already in progress may finish afterward.
     */
    NXR_PLATFORM_API void Cancel() noexcept;

    /**
     * @brief Requests cancellation and waits for observer and callback cleanup.
     * @param timeout Maximum wait. A zero or negative duration only checks completion.
     * @return True when the native registration and callback captures are released or the handle
     * is empty. False when cleanup is pending after a timeout or a call from a backend callback.
     * @details A false result still requests cancellation. The same handle can be checked again.
     * Moving or destroying the handle requires exclusive access.
     */
    [[nodiscard]] NXR_PLATFORM_API bool CancelAndWait(std::chrono::milliseconds timeout) noexcept;

private:

    friend class Backend;
    struct State;

    /**
     * @brief Stores the shared state used by the worker.
     * @param state State owned jointly by the handle and its worker.
     */
    explicit StatusSubscription(std::shared_ptr<State> state);

    /**
     * @brief Remains alive until both the handle and the worker release it.
     */
    std::shared_ptr<State> state_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_STATUS_SUBSCRIPTION_H
