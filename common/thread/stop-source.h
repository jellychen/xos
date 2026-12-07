/**
 * @file stop-source.h
 * @brief Defines the owner that requests cooperative cancellation.
 */

#ifndef COMMON_THREAD_STOP_SOURCE_H
#define COMMON_THREAD_STOP_SOURCE_H

#include "stop-token-value.h"

#include <utility>

namespace XOS::Common {

#if COMMON_USE_STD_STOP_TOKEN

/**
 * @brief Standard cancellation owner for SDKs with native C++20 cancellation.
 */
using StopSource = std::stop_source;

/**
 * @brief Construct a source without allocating shared state.
 */
inline constexpr auto NoStopState = std::nostopstate;

#else

/**
 * @brief Selects the constructor that leaves a cancellation source empty.
 */
struct NoStopStateTag {};

/**
 * @brief Construct a source without allocating shared state.
 */
inline constexpr NoStopStateTag NoStopState;

/**
 * @brief Creates a cancellation state and shares authority to stop it with copies.
 */
class StopSource final {
public:

    /**
     * @brief Allocate a new cancellation state.
     * @throws std::bad_alloc If state cannot be allocated.
     */
    StopSource() : state_(std::make_shared<Detail::StopState>()) {
    }

    /**
     * @brief Create an empty source.
     * @param tag Selects construction without a shared state.
     */
    explicit StopSource([[maybe_unused]] NoStopStateTag tag) noexcept {
    }

    /**
     * @brief Transfer the source and leave the former owner empty.
     * @param other Source whose state is transferred.
     */
    StopSource(StopSource&& other) noexcept = default;

    /**
     * @brief Retain the state and count the new source.
     * @param other Source whose state is shared.
     */
    StopSource(const StopSource& other) noexcept : state_(other.state_) {
        if (state_) {
            state_->sources_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    /**
     * @brief Exchange ownership and release the replaced source.
     * @param other Copy or moved source supplying the replacement state.
     * @return This source.
     */
    StopSource& operator=(StopSource other) noexcept {
        state_.swap(other.state_);
        return *this;
    }

    /**
     * @brief Release one owner's ability to request cancellation.
     */
    ~StopSource() {
        if (state_) {
            state_->sources_.fetch_sub(1, std::memory_order_release);
        }
    }

    /**
     * @brief Create a read-only observer of the shared state.
     * @return Token retaining the state, or empty for an empty source.
     */
    [[nodiscard]] StopToken get_token() const noexcept {
        return StopToken(state_);
    }

    /**
     * @brief Check whether this source holds a state.
     * @return True when this source can request cancellation.
     */
    [[nodiscard]] bool stop_possible() const noexcept {
        return static_cast<bool>(state_);
    }

    /**
     * @brief Observe whether cancellation has been requested.
     * @return True once the state has accepted a request.
     */
    [[nodiscard]] bool stop_requested() const noexcept {
        return get_token().stop_requested();
    }

    /**
     * @brief Compare the states held by two sources.
     * @param left First source to compare.
     * @param right Second source to compare.
     * @return True for the same state or two empty sources.
     */
    friend bool operator==(const StopSource& left, const StopSource& right) noexcept = default;

    /**
     * @brief Publish cancellation and invoke registered callbacks on this thread.
     * @return True only for the first request on a nonempty state.
     */
    bool request_stop() const noexcept {
        // Retain the state because a callback may release the final source.
        const auto state = state_;
        if (!state) {
            return false;
        }
        std::unique_lock lock(state->mutex_);
        if (state->stopped_.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }
        while (!state->callbacks_.empty()) {
            // Hold the claimed registration across invocation, even if it deregisters itself.
            auto callback = std::move(state->callbacks_.front());
            state->callbacks_.pop_front();
            callback->position_.reset();
            callback->caller_ = std::this_thread::get_id();
            lock.unlock();
            callback->Invoke();
            lock.lock();
            callback->caller_ = {};
            state->finished_.notify_all();

            // Destroy the callable outside the mutex in case it owns other registrations.
            lock.unlock();
            callback.reset();
            lock.lock();
        }
        return true;
    }

private:

    /**
     * @brief Shared cancellation state owned by this source, if any.
     */
    std::shared_ptr<Detail::StopState> state_;
};

#endif  // COMMON_USE_STD_STOP_TOKEN

}  // namespace XOS::Common

#endif  // COMMON_THREAD_STOP_SOURCE_H
