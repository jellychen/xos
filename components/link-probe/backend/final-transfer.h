/**
 * @file backend/final-transfer.h
 * @brief Transfers control from a completed probe to its awaiting frame.
 */

#ifndef XOS_LINK_PROBE_BACKEND_FINAL_TRANSFER_H
#define XOS_LINK_PROBE_BACKEND_FINAL_TRANSFER_H

#include <coroutine>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Leaves the completed frame suspended while transferring to the caller.
 */
struct FinalTransfer {
    /**
     * @brief Parent to resume, or the no-op coroutine for a root task.
     */
    std::coroutine_handle<> parent_;

    /**
     * @brief Prevent the completed frame from being destroyed while its result is needed.
     * @return False, so final suspension always occurs.
     */
    bool await_ready() const noexcept {
        return false;
    }

    /**
     * @brief Transfer control after the completed frame has suspended.
     * @return Parent continuation.
     */
    std::coroutine_handle<> await_suspend(std::coroutine_handle<>) const noexcept {
        return parent_;
    }

    /**
     * @brief Final suspension has no value to consume.
     */
    void await_resume() const noexcept {
    }
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_FINAL_TRANSFER_H
