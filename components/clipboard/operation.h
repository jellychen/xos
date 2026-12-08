/**
 * @file operation.h
 * @brief Keeps process-wide clipboard operations from overlapping or reentering.
 */

#ifndef XOS_CLIPBOARD_OPERATION_H
#define XOS_CLIPBOARD_OPERATION_H

#include <atomic>

namespace XOS::Clipboard::Detail {

/**
 * @brief Resume queued native work after a synchronous operation releases the clipboard.
 */
void ResumeAsyncOperations() noexcept;

/**
 * @brief Nonblocking lease for one clipboard operation, including a suspended browser call.
 */
class Operation final {
public:

    /**
     * @brief Try to acquire the clipboard without blocking a UI loop or a host callback.
     */
    Operation() noexcept : acquired_(TryAcquire()) {
    }

    Operation(const Operation&)            = delete;
    Operation& operator=(const Operation&) = delete;

    /**
     * @brief Release the clipboard only when this operation owns it.
     */
    ~Operation() {
        if (acquired_) {
            Release();
            ResumeAsyncOperations();
        }
    }

    /**
     * @brief Check whether the caller can proceed with this operation.
     * @return True if the clipboard was idle.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return acquired_;
    }

    /**
     * @brief Reserve the clipboard before handing queued work to a native dispatcher.
     * @return True when this caller owns the reservation.
     */
    [[nodiscard]] static bool TryAcquire() noexcept {
        return !active_.test_and_set(std::memory_order_acquire);
    }

    /**
     * @brief Release a reservation before delivering application completion.
     */
    static void Release() noexcept {
        active_.clear(std::memory_order_release);
    }

private:

    /**
     * @brief Shared operation state for native and host-backed transfers.
     */
    inline static std::atomic_flag active_{};

    /**
     * @brief Ownership of the current operation lease.
     */
    const bool acquired_;
};

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_OPERATION_H
