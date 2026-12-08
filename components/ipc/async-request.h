/**
 * @file async-request.h
 * @brief Sends one text request asynchronously and reports its reply or delivery status.
 */

#ifndef XOS_IPC_ASYNC_REQUEST_H
#define XOS_IPC_ASYNC_REQUEST_H

#include "channel.h"

#include <atomic>
#include <functional>
#include <memory>

namespace XOS::Ipc {

/**
 * @brief Describes a failed asynchronous request.
 */
struct RequestError {
    /**
     * @brief Original IPC error for diagnostics and recovery.
     */
    std::error_code code_;

    /**
     * @brief True when the receiver may already have the request.
     */
    bool delivery_unknown_ = false;
};

/**
 * @brief Carries the receiver's reply or a failure with delivery status.
 */
using TextReply = Common::Result<std::string, RequestError>;

/**
 * @brief Shares control of cancellation for asynchronous requests across threads.
 */
class RequestCancellation final {
public:

    /**
     * @brief Creates a new independent cancellation signal.
     * @throws std::bad_alloc If the signal cannot be allocated.
     */
    RequestCancellation() = default;

    /**
     * @brief Requests cancellation without waiting for I/O or a callback to finish.
     */
    void Cancel() const noexcept {
        if (cancelled_) {
            cancelled_->store(true, std::memory_order_relaxed);
        }
    }

private:

    friend Result<void> RequestTextAsync(
        Endpoint,
        std::string,
        std::function<void(TextReply)>,
        Common::Deadline,
        const RequestCancellation&);

    /**
     * @brief Signal retained by both the caller and each enrolled request.
     */
    std::shared_ptr<std::atomic<bool>> cancelled_ = std::make_shared<std::atomic<bool>>(false);
};

/**
 * @brief Submits one request without waiting for its connection, send or reply.
 * @param endpoint Address owned by the receiving application.
 * @param request UTF-8 or other text bytes, owned until sent.
 * @param reply Called once for an accepted submission during normal process operation.
 * @param deadline Time limit shared by connection, write and reply.
 * @return Success if submitted, or an error with no callback. device_or_resource_busy
 *         means the worker pool is full. Unsupported builds return operation_not_supported.
 * @details The callback runs on a worker and may run before this function returns. Keep it
 *          short and post UI updates to the application's own main-thread executor.
 *          Each request uses a dedicated connection and is sent at most once.
 *          At process shutdown, active I/O is cancelled and pending work can be discarded.
 */
[[nodiscard]] Result<void> RequestTextAsync(
    Endpoint                       endpoint,
    std::string                    request,
    std::function<void(TextReply)> reply,
    Common::Deadline               deadline = Common::Deadline::After(kDefaultTimeout));

/**
 * @brief Submits a request that the caller can cancel from any thread.
 * @param endpoint Address owned by the receiving application.
 * @param request Text bytes owned until sent.
 * @param reply Completion callback, with the same contract as the uncancellable overload.
 * @param deadline Time limit shared by connection, send and reply.
 * @param cancellation Signal retained until completion. Keep a copy to cancel the wait.
 * @return Submission status. An already cancelled signal returns operation_canceled immediately.
 * @details Cancellation before completion can report possible delivery. A reply that has
 *          already completed may still win a cancellation race.
 */
[[nodiscard]] Result<void> RequestTextAsync(
    Endpoint                       endpoint,
    std::string                    request,
    std::function<void(TextReply)> reply,
    Common::Deadline               deadline,
    const RequestCancellation&     cancellation);

}  // namespace XOS::Ipc

#endif  // XOS_IPC_ASYNC_REQUEST_H
