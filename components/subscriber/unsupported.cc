/**
 * @file unsupported.cc
 * @brief Keeps the public event bus usable as an inactive endpoint on unsupported builds.
 */

#include "event-bus.h"

#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
namespace XOS::Subscriber {

/**
 * @brief Access the inactive bus even during static destruction.
 * @return The shared inactive endpoint.
 */
EventBus& EventBus::Global() {
    static EventBus bus;
    return bus;
}

/**
 * @brief An unsupported bus is already closed.
 */
void EventBus::Close() noexcept {
}

/**
 * @brief Release an inactive token.
 */
Subscription::~Subscription() = default;

/**
 * @brief Move an inactive token.
 * @param other Source that remains inactive.
 */
Subscription::Subscription(Subscription&& other) noexcept = default;

/**
 * @brief Assign an inactive token.
 * @param other Source that remains inactive.
 * @return This inactive token.
 */
Subscription& Subscription::operator=(Subscription&& other) noexcept = default;

/**
 * @brief An inactive token owns no registration.
 */
void Subscription::Unsubscribe() const noexcept {
}

/**
 * @brief Query the inactive token.
 * @return Always false.
 */
bool Subscription::IsActive() const noexcept {
    return false;
}

}  // namespace XOS::Subscriber
#endif
