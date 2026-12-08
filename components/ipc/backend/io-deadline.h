/**
 * @file io-deadline.h
 * @brief Carries a deadline and an optional cooperative shutdown signal to native IPC.
 */

#ifndef XOS_IPC_BACKEND_IO_DEADLINE_H
#define XOS_IPC_BACKEND_IO_DEADLINE_H

#include <common/time/deadline.h>

#include <algorithm>
#include <atomic>
#include <system_error>

namespace XOS::Ipc::Detail {

/**
 * @brief Bounds native waits without polling on the uncancellable path.
 */
class IoDeadline final {
public:

    /**
     * @brief Wraps an absolute deadline and an optional, borrowed shutdown flag.
     * @param deadline Absolute deadline for the whole operation.
     * @param stop Flag that must outlive the operation, or null for deadline-only I/O.
     * @param cancel Optional caller-owned cancellation flag.
     */
    IoDeadline(
        Common::Deadline         deadline,
        const std::atomic<bool>* stop   = nullptr,
        const std::atomic<bool>* cancel = nullptr) noexcept
        : deadline_(deadline), stop_(stop), cancel_(cancel) {
    }

    /**
     * @brief Reports why the operation must stop before another I/O attempt.
     * @return Cancellation, timeout, or an empty error.
     */
    [[nodiscard]] std::error_code Error() const noexcept {
        if ((stop_ && stop_->load(std::memory_order_relaxed)) ||
            (cancel_ && cancel_->load(std::memory_order_relaxed))) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        return deadline_.IsExpired() ? std::make_error_code(std::errc::timed_out)
                                     : std::error_code{};
    }

    /**
     * @brief Bounds a native wait so a shutdown request is noticed promptly.
     * @return Time until the next check, rounded up to whole milliseconds.
     */
    [[nodiscard]] std::chrono::milliseconds WaitTime() const noexcept {
        using namespace std::chrono_literals;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline_.Remaining());
        return (stop_ || cancel_) ? std::min(remaining, 32ms) : remaining;
    }

    /**
     * @brief Returns the absolute deadline before any wait slicing.
     * @return Deadline on the monotonic clock.
     */
    [[nodiscard]] Common::Deadline Deadline() const noexcept {
        return deadline_;
    }

private:

    /**
     * @brief Absolute deadline and optional shutdown signal.
     */
    Common::Deadline         deadline_;
    const std::atomic<bool>* stop_;
    const std::atomic<bool>* cancel_;
};

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_IO_DEADLINE_H
