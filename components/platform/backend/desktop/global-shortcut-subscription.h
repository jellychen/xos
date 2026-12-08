/**
 * @file global-shortcut-subscription.h
 * @brief Owns a registered global shortcut.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_SUBSCRIPTION_H
#define NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_SUBSCRIPTION_H

#include "../api.h"

#include <functional>
#include <chrono>
#include <memory>

namespace XOS::Platform {

namespace Internal {
template <class Event>
class SystemEventWorker;
}

/**
 * @brief Receives an activation of the registered combination.
 */
using ShortcutCallback = std::function<void()>;

/**
 * @brief Keeps a system shortcut registered while the handle is alive.
 */
class GlobalShortcutSubscription final {
public:

    /**
     * @brief Cancels delivery and releases the platform registration.
     */
    NXR_PLATFORM_API ~GlobalShortcutSubscription();

    /**
     * @brief Transfers ownership of the registration.
     * @param other Handle to transfer.
     */
    NXR_PLATFORM_API GlobalShortcutSubscription(GlobalShortcutSubscription&& other) noexcept;

    /**
     * @brief Cancels the current registration and takes ownership of another.
     * @param other Handle to transfer.
     * @return This subscription.
     */
    NXR_PLATFORM_API GlobalShortcutSubscription& operator=(
        GlobalShortcutSubscription&& other) noexcept;

    /**
     * @brief Suppresses new callbacks and releases the registration and callback captures.
     * @details Concurrent cancellation calls may share one handle. Moving or destroying it
     * requires exclusive access. External cancellation waits for an active callback to finish.
     * Cancellation from a backend callback or capture destructor leaves cleanup to the worker.
     * On macOS, unregistering from another thread is queued on the main run loop.
     */
    NXR_PLATFORM_API void Cancel() noexcept;

    /**
     * @brief Requests cancellation and checks whether backend resources have been released.
     * @param timeout Maximum time to wait externally. Nonpositive values check immediately.
     * Use milliseconds::max() to wait without a deadline.
     * @return True after backend cleanup or for an empty handle. False means cleanup is pending.
     * @details Backend callbacks and capture destructors request cancellation without waiting.
     * macOS applies queued native removals when its main run loop runs.
     */
    [[nodiscard]] NXR_PLATFORM_API bool CancelAndWait(std::chrono::milliseconds timeout) noexcept;

private:

    friend class Backend;

    /**
     * @brief Owns the native registration and the worker that delivers callbacks.
     * @param registration Native cleanup token.
     * @param worker Callback worker.
     */
    GlobalShortcutSubscription(
        std::shared_ptr<void>                              registration,
        std::shared_ptr<Internal::SystemEventWorker<bool>> worker);

    /**
     * @brief Unregisters the native shortcut on release.
     */
    std::shared_ptr<void> registration_;
    /**
     * @brief Serializes delivery of activations.
     */
    std::shared_ptr<Internal::SystemEventWorker<bool>> worker_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_SUBSCRIPTION_H
