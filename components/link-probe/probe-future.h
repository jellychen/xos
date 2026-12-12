/**
 * @file probe-future.h
 * @brief Exposes completed diagnostics on SDKs without standard futures.
 */

#ifndef XOS_LINK_PROBE_PROBE_FUTURE_H
#define XOS_LINK_PROBE_PROBE_FUTURE_H

#include "cancellation.h"
#include "result.h"

#if XOS_LINK_PROBE_READY_ONLY
#include <chrono>
#include <utility>
#else
#include <future>
#endif

namespace XOS::LinkProbe {

#if XOS_LINK_PROBE_READY_ONLY
/**
 * @brief The only possible wait outcome on targets with immediate completion.
 */
enum class FutureStatus {
    ready
};

/**
 * @brief Move-only result with the consumption semantics of a ready future.
 */
class ProbeFuture {
public:

    /**
     * @brief Construct an empty future.
     */
    ProbeFuture() noexcept = default;

    /**
     * @brief Take ownership of a completed diagnostic.
     * @param result Outcome ready for immediate consumption.
     */
    explicit ProbeFuture(Result&& result) noexcept : result_(std::move(result)), valid_(true) {
    }

    /**
     * @brief Transfer a completed diagnostic.
     * @param other Future invalidated by the transfer.
     */
    ProbeFuture(ProbeFuture&& other) noexcept
        : result_(std::move(other.result_)), valid_(std::exchange(other.valid_, false)) {
    }

    /**
     * @brief Replace the previous result with the supplied future.
     * @param other Future to consume.
     * @return This future after the transfer.
     */
    ProbeFuture& operator=(ProbeFuture&& other) noexcept {
        if (this != &other) {
            result_ = std::move(other.result_);
            valid_  = std::exchange(other.valid_, false);
        }
        return *this;
    }

    /**
     * @brief Query whether this future still owns a result.
     * @return True until the result is moved or consumed.
     */
    [[nodiscard]] bool valid() const noexcept {
        return valid_;
    }

    /**
     * @brief Return immediately because the operation has finished.
     */
    void wait() const noexcept {
    }

    /**
     * @brief Query completion without requiring a clock.
     * @param timeout Maximum wait duration.
     * @return Always ready.
     */
    template <typename Rep, typename Period>
    [[nodiscard]] FutureStatus wait_for(
        [[maybe_unused]] std::chrono::duration<Rep, Period> timeout) const noexcept {
        return FutureStatus::ready;
    }

    /**
     * @brief Query completion without requiring a timer.
     * @param deadline Latest permitted completion time.
     * @return Always ready.
     */
    template <typename Clock, typename Duration>
    [[nodiscard]] FutureStatus wait_until(
        [[maybe_unused]] std::chrono::time_point<Clock, Duration> deadline) const noexcept {
        return FutureStatus::ready;
    }

    /**
     * @brief Consume the completed diagnostic.
     * @pre The future is valid.
     * @return Diagnostic result owned by the caller.
     */
    Result get() {
        valid_ = false;
        return std::move(result_);
    }

private:

    /** @brief Stored diagnostic and its consumption state. */
    Result result_;
    bool   valid_ = false;
};
#else
using FutureStatus = std::future_status;
using ProbeFuture  = std::future<Result>;
#endif

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_PROBE_FUTURE_H
