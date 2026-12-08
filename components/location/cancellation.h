/**
 * @file cancellation.h
 * @brief Defines a shared cancellation handle for location requests.
 */

#ifndef XOS_LOCATION_CANCELLATION_H
#define XOS_LOCATION_CANCELLATION_H

#include <atomic>
#include <memory>

namespace XOS::Location {

/**
 * @brief Shares one cancellation decision with all copies across threads.
 */
class Cancellation {
public:

    /**
     * @brief Create a new handle, initially active.
     */
    Cancellation() = default;

    /**
     * @brief Mark all requests using this handle as cancelled.
     */
    void Cancel() const noexcept {
        if (cancelled_) {
            cancelled_->store(true, std::memory_order_relaxed);
        }
    }

    /**
     * @brief Check whether cancellation was requested.
     * @return True after any copy has been cancelled.
     */
    [[nodiscard]] bool IsCancelled() const noexcept {
        return cancelled_ && cancelled_->load(std::memory_order_relaxed);
    }

private:

    /**
     * @brief Shared flag also used by builds without a thread scheduler.
     */
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
};

}  // namespace XOS::Location

#endif  // XOS_LOCATION_CANCELLATION_H
