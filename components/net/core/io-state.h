/**
 * @file io-state.h
 * @brief State shared by one suspended I/O operation and its reactor.
 */

#ifndef NXR_NET_DETAIL_IO_STATE_H
#define NXR_NET_DETAIL_IO_STATE_H

#include "stop-token.h"
#include "curl-support.h"

#include <chrono>
#include <coroutine>
#include <exception>
#include <functional>
#include <optional>

namespace Net::Detail {

/**
 * @brief Selects whether a protocol requires a single thread for all its operations.
 */
enum class IoAffinity {
    /**
     * @brief Distribute requests round-robin over all I/O threads.
     */
    ANY,

    /**
     * @brief Keep protocol calls with process-wide state on the same I/O thread.
     */
    SINGLE_SHARD,
};

/**
 * @brief Owns the suspension metadata embedded in a network coroutine.
 */
struct IoState {
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Resumable operation and type-erased completion routine.
     */
    std::coroutine_handle<> frame_;
    void (*finish_)(IoState&, std::exception_ptr) noexcept = nullptr;

    /**
     * @brief Deadline and cancellation signal for the whole operation.
     */
    Clock::time_point deadline_ = Clock::time_point::max();
    Net::StopToken   stop_;
    std::optional<Net::StopCallback<std::function<void()>>> cancel_wakeup_;

    /**
     * @brief Completion signal for an application callback that is already scheduled.
     */
    Net::StopToken callback_done_;
    std::optional<Net::StopCallback<std::function<void()>>> callback_wakeup_;

    /**
     * @brief Scheduling constraint applied at reactor admission.
     */
    IoAffinity affinity_ = IoAffinity::ANY;

    /**
     * @brief libcurl transfer to add and the transfer currently attached to the worker.
     */
    CURL* submit_   = nullptr;
    CURL* attached_ = nullptr;

    /**
     * @brief For CONNECT_ONLY, retains the easy handle through reactor detachment.
     */
    std::shared_ptr<CURL> retained_;

    /**
     * @brief Readiness interests, optional timer and last observed socket events.
     */
    curl_waitfd       socket_{CURL_SOCKET_BAD, 0, 0};
    Clock::time_point wake_   = Clock::time_point::max();
    short             events_ = 0;

    /**
     * @brief Optional native protocol service routine and its coroutine-owned context.
     */
    bool (*progress_)(IoState&, void*) = nullptr;
    void* context_                     = nullptr;

    /**
     * @brief Network result or reactor failure delivered at the next suspension point.
     */
    CURLcode           result_ = CURLE_OK;
    std::exception_ptr failure_;

    /**
     * @brief Scheduling state for newly submitted, ready and callback-draining work.
     */
    bool ready_   = true;
    bool started_ = false;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_IO_STATE_H
