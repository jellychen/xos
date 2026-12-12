/**
 * @file reading-future.h
 * @brief Keeps one-shot results accessible on runtimes without standard futures.
 */

#ifndef XOS_SENSORS_READING_FUTURE_H
#define XOS_SENSORS_READING_FUTURE_H

#include "error.h"
#include "reading.h"
#include "thread-model.h"

#include <chrono>
#include <optional>
#include <utility>

#if !defined(XOS_SENSORS_NO_STD_FUTURE)
#include <future>
#endif

namespace XOS::Sensors {

#if defined(XOS_SENSORS_NO_STD_FUTURE)
/**
 * @brief Completion state when the runtime can only return immediate diagnostics.
 */
enum class FutureStatus {
    /**
     * @brief The result is available, matching the spelling of std::future_status::ready.
     */
    ready
};

/**
 * @brief Owns an immediate error on targets without standard futures or worker threads.
 * @details Use auto and get() in the same way as with a standard reading future.
 */
class [[nodiscard]] ReadingFuture final {
public:

    /**
     * @brief Constructs an already completed request.
     * @param error Validation, platform or scheduler error.
     */
    explicit ReadingFuture(Error error) noexcept : error_(error) {
    }

    /**
     * @brief Transfers the right to consume the result.
     * @param other Future invalidated by the transfer.
     */
    ReadingFuture(ReadingFuture&& other) noexcept : error_(std::exchange(other.error_, {})) {
    }

    /**
     * @brief Replaces the current result.
     * @param other Future invalidated by the transfer.
     * @return This future.
     */
    ReadingFuture& operator=(ReadingFuture&& other) noexcept {
        error_ = std::exchange(other.error_, {});
        return *this;
    }

    /**
     * @brief Checks ownership of the completed request.
     * @return True until moved or consumed.
     */
    [[nodiscard]] bool valid() const noexcept {
        return error_.has_value();
    }

    /**
     * @brief Returns immediately because the result is ready.
     */
    void wait() const noexcept {
    }

    /**
     * @brief Reports completion without blocking.
     * @param timeout Unused maximum wait.
     * @return The ready state.
     */
    template <class Rep, class Period>
    [[nodiscard]] FutureStatus wait_for(
        [[maybe_unused]] std::chrono::duration<Rep, Period> timeout) const noexcept {
        return FutureStatus::ready;
    }

    /**
     * @brief Reports completion without querying the clock.
     * @param deadline Unused wait deadline.
     * @return The ready state.
     */
    template <class Clock, class Duration>
    [[nodiscard]] FutureStatus wait_until(
        [[maybe_unused]] std::chrono::time_point<Clock, Duration> deadline) const noexcept {
        return FutureStatus::ready;
    }

    /**
     * @brief Consumes the request.
     * @return The original failure, or INVALID_ARGUMENT if already consumed.
     */
    [[nodiscard]] Result<Reading> get() noexcept {
        return Result<Reading>::Failure(
            std::exchange(error_, {}).value_or(Error{ErrorCode::INVALID_ARGUMENT}));
    }

private:

    /**
     * @brief Failure retained until get() or a move operation.
     */
    std::optional<Error> error_;
};
#else
/**
 * @brief Standard future owning one reading or a typed error.
 */
using ReadingFuture = std::future<Result<Reading>>;

/**
 * @brief Status returned when polling a reading future.
 */
using FutureStatus = std::future_status;
#endif

}  // namespace XOS::Sensors

#endif  // XOS_SENSORS_READING_FUTURE_H
