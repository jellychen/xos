/**
 * @file io-wait.h
 * @brief Awaitable libcurl transfers, socket readiness and timers.
 */

#ifndef NXR_NET_DETAIL_IO_WAIT_H
#define NXR_NET_DETAIL_IO_WAIT_H

#include "io-state.h"

#include <utility>

namespace Net::Detail {

/**
 * @brief Describes the next I/O event required by a network coroutine.
 */
struct IoWait {
    /**
     * @brief Transfer to attach and optional owner for a CONNECT_ONLY socket.
     */
    CURL*                 easy_ = nullptr;
    std::shared_ptr<CURL> retained_;

    /**
     * @brief Native socket interests when waiting outside libcurl.
     */
    curl_waitfd socket_{CURL_SOCKET_BAD, 0, 0};

    /**
     * @brief Optional timer or signal for a scheduled callback to finish.
     */
    IoState::Clock::time_point wake_           = IoState::Clock::time_point::max();
    Net::StopToken            callback_done_;

    /**
     * @brief Optional service routine that can update interests without resuming the coroutine.
     */
    bool (*progress_)(IoState&, void*) = nullptr;
    void* context_                     = nullptr;

    /**
     * @brief Points to the awaiting coroutine's state after it suspends.
     */
    IoState* state_ = nullptr;

    /**
     * @brief Require the reactor to process the requested event.
     * @return False because a reactor iteration is required.
     */
    bool await_ready() const noexcept {
        return false;
    }

    /**
     * @brief Publish interests in the awaiting coroutine's operation state.
     * @tparam Promise Reactor-aware coroutine promise.
     * @param frame Coroutine being suspended.
     */
    template <typename Promise>
    void await_suspend(std::coroutine_handle<Promise> frame) noexcept {
        state_          = &frame.promise();
        state_->submit_ = easy_;
        if (retained_) {
            state_->retained_ = std::move(retained_);
        }
        state_->socket_         = socket_;
        state_->wake_           = wake_;
        state_->events_         = 0;
        state_->result_         = CURLE_OK;
        state_->callback_done_  = std::move(callback_done_);
        state_->progress_       = progress_;
        state_->context_        = context_;
    }

    /**
     * @brief Obtain the last libcurl result and native readiness flags.
     * @return Transfer result and socket readiness.
     * @throws Error If the reactor failed, the operation expired or it was cancelled.
     */
    std::pair<CURLcode, short> await_resume() const {
        if (state_->failure_) {
            std::rethrow_exception(std::exchange(state_->failure_, {}));
        }
        return {state_->result_, state_->events_};
    }
};

/**
 * @brief Suspend while libcurl runs a transfer on the shared poller.
 * @param easy Handle borrowed until the suspension ends.
 * @return Transfer awaitable.
 */
inline IoWait AwaitCurl(CURL* easy) {
    IoWait wait;
    wait.easy_ = easy;
    return wait;
}

/**
 * @brief Suspend until libcurl establishes a CONNECT_ONLY connection.
 * @param easy Owning easy handle retained until the coroutine finishes.
 * @return Connect-only transfer awaitable.
 */
inline IoWait AwaitConnection(std::shared_ptr<CURL> easy) {
    IoWait wait    = AwaitCurl(easy.get());
    wait.retained_ = std::move(easy);
    return wait;
}

/**
 * @brief Suspend until a native socket can make more progress.
 * @param fd Socket borrowed until the suspension ends.
 * @param interests libcurl readiness mask.
 * @param wake Optional earliest resumption time even when the socket remains idle.
 * @return Socket readiness awaitable.
 */
inline IoWait AwaitSocket(
    curl_socket_t fd,
    short interests,
    IoState::Clock::time_point wake = IoState::Clock::time_point::max()) {
    IoWait wait;
    wait.socket_ = {fd, interests, 0};
    wait.wake_ = wake;
    return wait;
}

/**
 * @brief Suspend until the given steady-clock time.
 * @param wake Earliest resumption time.
 * @return Timer awaitable.
 */
inline IoWait AwaitTime(IoState::Clock::time_point wake) {
    IoWait wait;
    wait.wake_ = wake;
    return wait;
}

/**
 * @brief Suspend until a scheduled application callback finishes or its queue deadline arrives.
 * @param done Signal requested by the callback after storing its result.
 * @param wake Optional deadline for abandoning a callback that has yet to start.
 * @return Awaitable for the completion signal or the optional deadline.
 */
inline IoWait AwaitCallback(
    Net::StopToken             done,
    IoState::Clock::time_point wake = IoState::Clock::time_point::max()) {
    IoWait wait;
    wait.wake_          = wake;
    wait.callback_done_ = std::move(done);
    return wait;
}

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_IO_WAIT_H
