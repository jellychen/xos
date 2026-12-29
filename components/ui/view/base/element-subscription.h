/**
 * @file element-subscription.h
 * @brief Disconnect a view event listener when its move-only subscription is released.
 */

#ifndef XOS_UI_VIEW_BASE_ELEMENT_SUBSCRIPTION_H
#define XOS_UI_VIEW_BASE_ELEMENT_SUBSCRIPTION_H

#include "element.h"

namespace XOS::UI {

/**
 * @brief Disconnect a view event listener when its move-only subscription is released.
 */
class Element::Subscription final {
public:

    /**
     * @brief Use the default initial state of the subscription.
     */
    Subscription() = default;

    /**
     * @brief Prevent copying of the subscription instance.
     */
    Subscription(const Subscription&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    Subscription& operator=(const Subscription&) = delete;

    /**
     * @brief Transfer the subscription state from the source instance.
     * @param other Instance used for comparison or transfer.
     */
    Subscription(Subscription&& other) noexcept;

    /**
     * @brief Replace the state of this instance with the supplied state.
     * @param other Instance used for comparison or transfer.
     * @return A reference to this instance.
     */
    Subscription& operator=(Subscription&& other) noexcept;

    /**
     * @brief Release the resources retained by the subscription instance.
     */
    ~Subscription() {
        Reset();
    }

    /**
     * @brief Release the active registration and detach the listener.
     */
    void Reset() noexcept;

    explicit operator bool() const noexcept {
        return id_ && !owner_.expired();
    }

private:

    friend class Element;

    /**
     * @brief Initialize the subscription.
     * @param owner Owner associated with the operation.
     * @param id Stable identifier for the target.
     */
    Subscription(std::weak_ptr<Element> owner, ListenerId id) noexcept
        : owner_(std::move(owner)), id_(id) {
    }

    /**
     * @brief Parent object responsible for this instance and its lifecycle.
     */
    std::weak_ptr<Element> owner_;

    /**
     * @brief Stable identity used for lookup across updates.
     */
    ListenerId id_ = 0;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_BASE_ELEMENT_SUBSCRIPTION_H
