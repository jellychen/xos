/**
 * @file backend/io-wait.h
 * @brief Registers a suspended probe's single outstanding readiness interest.
 */

#ifndef XOS_LINK_PROBE_BACKEND_IO_WAIT_H
#define XOS_LINK_PROBE_BACKEND_IO_WAIT_H

#include "socket.h"

#include <coroutine>
#include <cstdint>
#include <utility>

namespace XOS::LinkProbe::Detail {

#if defined(_WIN32)
using IoHandle = void*;
#else
using IoHandle = SocketHandle;
#endif

/**
 * @brief Carries one suspended I/O wait between a probe and its execution loop.
 */
struct IoWait {
    /**
     * @brief Socket or Windows completion event and readiness direction.
     */
    IoHandle handle_{};
    bool     write_ = false;
    /**
     * @brief Native request handle retained until its completion event signals.
     */
    void* pending_request_ = nullptr;
    /**
     * @brief Specific overlapped operation, or null for an event-signalled IP Helper request.
     */
    void* overlapped_ = nullptr;
    /**
     * @brief Whether cancellation has already been requested from the OS.
     */
    bool cancel_sent_ = false;
    /**
     * @brief Native registration key and asynchronous registration failure, owned by the reactor.
     */
    std::uintptr_t key_       = 0;
    int            arm_error_ = 0;
#if defined(_WIN32)
    /**
     * @brief The completion port and native callback registration for this interest.
     */
    void* port_         = nullptr;
    void* registration_ = nullptr;
#endif
    /**
     * @brief Deadline for completion, or the maximum time point for native timeouts.
     */
    Clock::time_point deadline_{};
    /**
     * @brief Suspended child frame to resume.
     */
    std::coroutine_handle<> next_;
    /**
     * @brief Outcome set by the execution loop before resuming the child.
     */
    WaitStatus status_ = WaitStatus::POLL_FAILED;
    int        error_  = 0;

    /**
     * @brief Configure an interest and suspend until the loop supplies a result.
     * @param handle Socket descriptor or owned native completion event.
     * @param write True for writable readiness on POSIX.
     * @param deadline Monotonic deadline or the maximum time point.
     * @param request Native handle that must finish before cleanup, or null.
     * @param overlapped Specific overlapped operation that posts directly to IOCP, or null.
     * @return Awaiter borrowed from the parent operation.
     */
    IoWait& Ready(
        IoHandle          handle,
        bool              write,
        Clock::time_point deadline,
        void*             request    = nullptr,
        void*             overlapped = nullptr) noexcept {
        handle_          = handle;
        write_           = write;
        deadline_        = deadline;
        pending_request_ = request;
        overlapped_      = overlapped;
        cancel_sent_     = false;
        error_           = 0;
        arm_error_       = 0;
        return *this;
    }

    /**
     * @brief Always let the loop collect readiness.
     * @return False.
     */
    bool await_ready() const noexcept {
        return false;
    }

    /**
     * @brief Store the frame that is suspended on this interest.
     * @param child Waiting probe frame.
     */
    void await_suspend(std::coroutine_handle<> child) noexcept {
        next_ = child;
    }

    /**
     * @brief Get the wait outcome supplied by the loop.
     * @return Readiness, timeout, cancellation, or a native error.
     */
    WaitStatus await_resume() const noexcept {
        return status_;
    }

    /**
     * @brief Publish a wait outcome and advance the saved child.
     * @param status Wait result supplied by the loop.
     * @param error Native error associated with a failed wait.
     */
    void Resume(WaitStatus status, int error = 0) {
        status_ = status;
        error_  = error;
        std::exchange(next_, {}).resume();
    }
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_IO_WAIT_H
