/**
 * @file system-preference-subscription.h
 * @brief Owns a registration for system preference changes.
 */

#ifndef NXR_OS_SYSTEM_PREFERENCE_SUBSCRIPTION_H
#define NXR_OS_SYSTEM_PREFERENCE_SUBSCRIPTION_H

#include "result.h"
#include "system-theme.h"

#include <functional>
#include <memory>
#include <string>

namespace XOS::OS {

/**
 * @brief Owns one language or theme subscription and cancels it on destruction.
 */
class SystemPreferenceSubscription final {
public:

    /**
     * @brief Transfer an active registration.
     * @param other Registration to take.
     */
    SystemPreferenceSubscription(SystemPreferenceSubscription&& other) noexcept = default;

    /**
     * @brief Cancel the current registration and take another one.
     * @param other Registration to take.
     * @return This subscription.
     */
    SystemPreferenceSubscription& operator=(SystemPreferenceSubscription&& other) noexcept;

    /**
     * @brief Cancel the owned registration.
     */
    ~SystemPreferenceSubscription();

    /**
     * @brief Stop future callbacks. This also works inside the subscription's callback.
     * @details When called from another thread, waits for this subscription's active callback.
     *          Synchronize concurrent operations on the same handle.
     */
    void Unsubscribe() noexcept;

private:

    /**
     * @brief Retains the shared registration and invokes its cancellation operation.
     * @param registration Opaque registration owner.
     * @param cancel Non-throwing cancellation function for the registration.
     */
    SystemPreferenceSubscription(
        std::shared_ptr<void> registration,
        void (*cancel)(void*) noexcept) noexcept;

    /**
     * @brief Opaque owner and cancellation operation for the current registration.
     */
    std::shared_ptr<void> registration_;
    void (*cancel_)(void*) noexcept;

    friend Result<SystemPreferenceSubscription> SubscribeSystemLanguage(
        std::function<void(const std::string&)> callback);
    friend Result<SystemPreferenceSubscription> SubscribeSystemTheme(
        std::function<void(SystemTheme)> callback);
};

}  // namespace XOS::OS

#endif  // NXR_OS_SYSTEM_PREFERENCE_SUBSCRIPTION_H
