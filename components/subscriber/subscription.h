/**
 * @file subscription.h
 * @brief Defines the lifetime token for an event bus registration.
 */

#ifndef XOS_SUBSCRIBER_SUBSCRIPTION_H
#define XOS_SUBSCRIBER_SUBSCRIPTION_H

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
#include "synchronization.h"

#include <memory>
#endif

namespace XOS::Subscriber {

namespace Detail {

struct Listener;

}  // namespace Detail

/**
 * @brief Owns the right to cancel a single event bus registration.
 * @details Moving, assigning, unsubscribing, and querying can run concurrently on live
 *          tokens. Keep each token alive for operations on it.
 */
class Subscription final {
public:

    /**
     * @brief Create an empty token suitable for later move assignment.
     */
    Subscription() noexcept = default;

    /**
     * @brief Unsubscribe the registration, if still active.
     */
    ~Subscription();

    /**
     * @brief Transfer ownership of a registration and empty the source token.
     * @param other Token to move from.
     */
    Subscription(Subscription&& other) noexcept;

    /**
     * @brief Replace this registration with the one owned by another token.
     * @param other Token to move from. Self-assignment preserves the registration.
     * @return This token.
     */
    Subscription& operator=(Subscription&& other) noexcept;

    /**
     * @brief Cancel future delivery to this registration.
     * @details Safe to repeat and to call from a callback. This call does not wait for
     *          deliveries already selected by concurrent publishers. Such deliveries
     *          can start or finish after this call returns.
     */
    void Unsubscribe() const noexcept;

    /**
     * @brief Check whether this token refers to an active registration.
     * @return True if the bus and registration are live and cancellation has yet to occur.
     * @details The result is a point-in-time observation when cancellation runs concurrently.
     */
    [[nodiscard]] bool IsActive() const noexcept;

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
private:

    friend class EventBus;

    /**
     * @brief Create a token for a registered listener.
     * @param listener Listener to cancel through this token.
     */
    explicit Subscription(const std::shared_ptr<Detail::Listener>& listener) noexcept;

    /**
     * @brief Guards transfers and observations of the registration identified by this token.
     */
    mutable Detail::Mutex mutex_;

    /**
     * @brief Identity of the registration, valid while retained by the bus or a publisher.
     */
    std::weak_ptr<Detail::Listener> listener_;
#endif
};

}  // namespace XOS::Subscriber

#endif  // XOS_SUBSCRIBER_SUBSCRIPTION_H
