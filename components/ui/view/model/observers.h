/**
 * @file observers.h
 * @brief Deliver mutation-safe notifications to active observation handles.
 */

#ifndef XOS_UI_VIEW_MODEL_OBSERVERS_H
#define XOS_UI_VIEW_MODEL_OBSERVERS_H

#include "observation.h"

namespace XOS::UI {

namespace Detail {

/**
 * @brief Only the subscriber retains its callback. Snapshot the initial length, not
 * the vector. Changes during delivery take effect without copying any handlers.
 */
template <class... Args>
class Observers final {
public:

    using Handler = std::function<void(Args...)>;

    /**
     * @brief Register a callback until its observation token is released.
     * @param handler Callback to register for the requested operation.
     * @return A token that keeps the subscription active until released.
     */
    Observation Add(Handler handler) {
        if (!handler) {
            return {};
        }
        if (!depth_) {
            std::erase_if(slots_, [](const auto& slot) { return slot.expired(); });
        }
        auto slot = std::make_shared<Handler>(std::move(handler));
        slots_.push_back(slot);
        return Observation(std::move(slot));
    }

    /**
     * @brief Deliver a change to the current set of live observers.
     */
    void Notify(Args... args) {
        /**
         * @brief Limits observer notification lifetime and defers removal during nested dispatch.
         */
        struct Scope {
            /**
             * @brief Depth used by the observers.
             */
            unsigned& depth_;

            /**
             * @brief Release the resources retained by the scope instance.
             */
            ~Scope() {
                --depth_;
            }
        } scope{depth_};

        ++depth_;
        for (std::size_t i = 0, end = slots_.size(); i < end; ++i) {
            if (const auto callback = slots_[i].lock()) {
                (*callback)(args...);
            } else {
                expired_ = true;
            }
        }
        if (expired_ && depth_ == 1) {
            std::erase_if(slots_, [](const auto& slot) { return slot.expired(); });
            expired_ = false;
        }
    }

    /**
     * @brief Check whether callbacks are running in a nested delivery.
     * @return True when callbacks are running in a nested delivery.
     */
    [[nodiscard]] bool IsNotifying() const noexcept {
        return depth_ != 0;
    }

private:

    /**
     * @brief Number of nested notification scopes still using the listener list.
     */
    unsigned depth_ = 0;

    /**
     * @brief Whether detached slots require cleanup after dispatch.
     */
    bool expired_ = false;

    /**
     * @brief Listener registrations in notification order.
     */
    std::vector<std::weak_ptr<Handler>> slots_;
};

}

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_OBSERVERS_H
