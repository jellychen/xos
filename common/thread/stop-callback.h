/**
 * @file stop-callback.h
 * @brief Defines a scoped registration for cooperative cancellation callbacks.
 */

#ifndef COMMON_THREAD_STOP_CALLBACK_H
#define COMMON_THREAD_STOP_CALLBACK_H

#include "stop-token-value.h"

#include <utility>

namespace XOS::Common {

#if COMMON_USE_STD_STOP_TOKEN

/**
 * @brief Standard scoped registration for SDKs with native C++20 cancellation.
 * @tparam Callback Callable invoked when cancellation is requested.
 */
template <typename Callback>
using StopCallback = std::stop_callback<Callback>;

#else

/**
 * @brief Registers one callable and releases it safely when the owner is destroyed.
 * @tparam Callback Callable invoked once when cancellation is requested.
 */
template <typename Callback>
class StopCallback final {
public:

    /**
     * @brief Register a callable or invoke it immediately if cancellation has already occurred.
     * @tparam Function Argument used to construct the owned callable.
     * @param token Observer of the state to register with.
     * @param function Callable borrowed or moved while constructing the registration.
     * @throws std::bad_alloc If the registration cannot be allocated.
     */
    template <typename Function>
    explicit StopCallback(const StopToken& token, Function&& function)
        : state_(token.state_),
          callback_(std::make_shared<Registration>(std::forward<Function>(function))) {
        if (!state_) {
            return;
        }
        // Callable construction can rebind the borrowed token. Use the captured state
        // consistently for the decision and the registration.
        std::unique_lock lock(state_->mutex_);
        if (state_->stopped_.load(std::memory_order_acquire)) {
            lock.unlock();
            callback_->Invoke();
        } else if (state_->sources_.load(std::memory_order_acquire) != 0) {
            // Only retain the callback while a source can still request cancellation.
            callback_->position_ = state_->callbacks_.insert(state_->callbacks_.begin(), callback_);
        }
    }

    /**
     * @brief Disallow duplicating a registration.
     * @param other Registration that would be copied.
     */
    StopCallback(const StopCallback& other) = delete;

    /**
     * @brief Disallow replacing a registration by copy.
     * @param other Registration that would be copied.
     * @return This registration.
     */
    StopCallback& operator=(const StopCallback& other) = delete;

    /**
     * @brief Remove a pending callback or wait for execution on a different thread.
     */
    ~StopCallback() {
        if (!state_) {
            return;
        }
        std::unique_lock lock(state_->mutex_);
        if (callback_->position_) {
            state_->callbacks_.erase(*callback_->position_);
        } else {
            // A callback can release its own registration without waiting for itself.
            const auto self     = std::this_thread::get_id();
            const auto finished = [&]() noexcept {
                return callback_->caller_ == std::thread::id{} || callback_->caller_ == self;
            };
            state_->mutex_.Await(Condition(&finished));
        }
    }

private:

    /**
     * @brief Owns the concrete callable while the state holds a type-erased registration.
     */
    struct Registration final : Detail::StopRegistration {
        /**
         * @brief Store a callable for later invocation.
         * @tparam Function Argument used to construct the callable.
         * @param function Callable to store.
         */
        template <typename Function>
        explicit Registration(Function&& function) : callback_(std::forward<Function>(function)) {
        }

        /**
         * @brief Invoke once with the value category selected by the callback type.
         */
        void Invoke() noexcept override {
            std::forward<Callback>(callback_)();
        }

        /**
         * @brief Callable retained until deregistration or completion.
         */
        Callback callback_;
    };

    /**
     * @brief State and registration retained through cancellation or deregistration.
     */
    std::shared_ptr<Detail::StopState> state_;
    std::shared_ptr<Registration>      callback_;
};

#endif  // COMMON_USE_STD_STOP_TOKEN

}  // namespace XOS::Common

#endif  // COMMON_THREAD_STOP_CALLBACK_H
