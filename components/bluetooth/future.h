/**
 * @file future.h
 * @brief Keeps asynchronous error results usable on C++ libraries without standard futures.
 */

#ifndef XOS_IO_BLUETOOTH_FUTURE_H
#define XOS_IO_BLUETOOTH_FUTURE_H

#include <chrono>
#include <utility>

/*
 * Some single-threaded libraries ship a <future> header with no declarations.
 * Keep the standard type wherever it exists, including single-threaded WebAssembly SDKs.
 */
#if !__has_include(<future>) || defined(_LIBCPP_HAS_NO_THREADS) || \
    (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    (defined(__GLIBCXX__) && !defined(_GLIBCXX_HAS_GTHREADS))
#define XOS_BLUETOOTH_READY_FUTURE
#else
#include <future>
#endif

namespace XOS::Bluetooth {

#if defined(XOS_BLUETOOTH_READY_FUTURE)
/**
 * @brief The only wait outcome when all operations finish immediately.
 */
enum class FutureStatus {
    /**
     * @brief The operation has already finished, matching std::future_status::ready.
     */
    ready
};

/**
 * @brief Holds one completed result on libraries that do not provide std::future.
 * @tparam T Bluetooth result returned by the asynchronous method.
 */
template <typename T>
class [[nodiscard]] Future {
public:

    /**
     * @brief Takes ownership of an immediately available result.
     * @param value Completed operation result.
     */
    explicit Future(T&& value) : value_(std::move(value)) {
    }

    /**
     * @brief Transfers the sole right to consume the result.
     * @param other Future that becomes invalid.
     */
    Future(Future&& other) noexcept
        : value_(std::move(other.value_)), valid_(std::exchange(other.valid_, false)) {
    }

    /**
     * @brief Replaces this result with another future's result.
     * @param other Future that becomes invalid.
     * @return This future after the transfer.
     */
    Future& operator=(Future&& other) noexcept {
        if (this != &other) {
            value_ = std::move(other.value_);
            valid_ = std::exchange(other.valid_, false);
        }
        return *this;
    }

    /**
     * @brief Checks whether the result can still be consumed.
     * @return True until the result is moved or consumed.
     */
    [[nodiscard]] bool valid() const noexcept {
        return valid_;
    }

    /**
     * @brief Returns immediately because the operation has finished.
     */
    void wait() const noexcept {
    }

    /**
     * @brief Polls completion without using a timer.
     * @param timeout Unused wait duration.
     * @return The ready status.
     */
    template <typename Rep, typename Period>
    [[nodiscard]] FutureStatus wait_for(std::chrono::duration<Rep, Period> timeout) const noexcept {
        static_cast<void>(timeout);
        return FutureStatus::ready;
    }

    /**
     * @brief Polls completion without querying the clock.
     * @param deadline Unused wait deadline.
     * @return The ready status.
     */
    template <typename Clock, typename Duration>
    [[nodiscard]] FutureStatus wait_until(
        std::chrono::time_point<Clock, Duration> deadline) const noexcept {
        static_cast<void>(deadline);
        return FutureStatus::ready;
    }

    /**
     * @brief Consumes this future's result.
     * @pre The future is valid.
     * @return The stored result.
     */
    [[nodiscard]] T get() {
        valid_ = false;
        return std::move(value_);
    }

private:

    /**
     * @brief Completed value and whether it is still available to the caller.
     */
    T    value_;
    bool valid_ = true;
};
#else
/**
 * @brief Standard future returned by Bluetooth asynchronous methods.
 * @tparam T Bluetooth result type.
 */
template <typename T>
using Future = std::future<T>;

/**
 * @brief Status returned when polling a Bluetooth future.
 */
using FutureStatus = std::future_status;
#endif

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_FUTURE_H
