/**
 * @file global-input-subscription.h
 * @brief Owns an observation of keyboard or mouse events in the desktop session.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_SUBSCRIPTION_H
#define NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_SUBSCRIPTION_H

#include "global-input-event.h"
#include "../api.h"

#include <memory>

namespace XOS::Platform {

namespace Internal {
template <class Event>
class SystemEventWorker;
}

/**
 * @brief Keeps a read-only desktop input listener active while the handle is owned.
 */
class GlobalInputSubscription final {
public:

    /**
     * @brief Stops delivery and releases the native listener.
     */
    NXR_PLATFORM_API ~GlobalInputSubscription();

    /**
     * @brief Transfers the input listener.
     * @param other Handle to move from.
     */
    NXR_PLATFORM_API GlobalInputSubscription(GlobalInputSubscription&& other) noexcept;

    /**
     * @brief Cancels the previous listener and takes ownership of another.
     * @param other Handle to move from.
     * @return This handle.
     */
    NXR_PLATFORM_API GlobalInputSubscription& operator=(GlobalInputSubscription&& other) noexcept;

    /**
     * @brief Stops delivery and releases the callback and native resources.
     * @details External calls wait for an in-flight callback. Calls from backend callbacks
     * defer cleanup. Cancellation may be concurrent. Moving or destroying requires exclusive use.
     */
    NXR_PLATFORM_API void Cancel() noexcept;

private:

    friend class Backend;

    /**
     * @brief Stores the running native listener and callback worker.
     * @param registration Native cleanup token.
     * @param worker Worker that serializes callbacks.
     */
    GlobalInputSubscription(
        std::shared_ptr<void>                                          registration,
        std::shared_ptr<Internal::SystemEventWorker<GlobalInputEvent>> worker);

    /**
     * @brief Owns the native listener.
     */
    std::shared_ptr<void> registration_;
    /**
     * @brief Owns queued events and callback delivery.
     */
    std::shared_ptr<Internal::SystemEventWorker<GlobalInputEvent>> worker_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_SUBSCRIPTION_H
