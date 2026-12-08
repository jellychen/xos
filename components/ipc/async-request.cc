/**
 * @file async-request.cc
 * @brief Executes independent requests on a bounded set of background workers.
 */

#include "async-request.h"

#include "backend/target.h"

#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
#include "backend/io-deadline.h"

#include <array>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <new>
#include <thread>
#include <utility>
#endif

namespace XOS::Ipc {

#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
namespace Detail {

/**
 * @brief Owns the inputs for a single submitted exchange.
 */
struct PendingRequest {
    Endpoint                       endpoint_;  ///< Address to connect to.
    std::string                    text_;      ///< Bytes to send as one frame.
    std::function<void(TextReply)> reply_;     ///< Completion callback.
    Common::Deadline               deadline_;  ///< Absolute deadline for the entire exchange.
    std::shared_ptr<const std::atomic<bool>> cancelled_;  ///< Optional caller cancellation signal.

    /**
     * @brief Sends one text frame and waits for one reply without replaying the request.
     * @param stop Worker pool shutdown flag.
     * @return Reply or a failure with the most conservative delivery status.
     */
    [[nodiscard]] TextReply Exchange(const std::atomic<bool>& stop) const;
};

/**
 * @brief Sends one text frame and reads one reply without replaying the request.
 * @param stop Worker pool shutdown flag.
 * @return Reply or a failure with the most conservative delivery status.
 */
TextReply PendingRequest::Exchange(const std::atomic<bool>& stop) const {
    bool mayHaveArrived = false;
    try {
        const IoDeadline deadline(deadline_, &stop, cancelled_.get());
        auto             connection = Channel::ConnectWhenReadyWithDeadline(endpoint_, deadline);
        if (!connection) {
            return TextReply::Failure(RequestError{connection.GetError(), false});
        }
        auto& channel  = connection.GetValue();
        mayHaveArrived = true;
        const auto bytes =
            std::span(reinterpret_cast<const std::uint8_t*>(text_.data()), text_.size());
        const auto sent = channel.SendFrame(bytes, deadline);
        if (!sent) {
            return TextReply::Failure(RequestError{sent.GetError(), !channel.IsOpen()});
        }
        std::string reply;
        const auto  received = channel.ReceiveTextWithDeadline(reply, deadline);
        if (!received) {
            return TextReply::Failure(RequestError{received.GetError(), true});
        }
        return TextReply::Success(std::move(reply));
    } catch (const std::bad_alloc&) {
        return TextReply::Failure(
            RequestError{std::make_error_code(std::errc::not_enough_memory), mayHaveArrived});
    } catch (const std::system_error& error) {
        return TextReply::Failure(RequestError{error.code(), mayHaveArrived});
    } catch (...) {
        return TextReply::Failure(
            RequestError{std::make_error_code(std::errc::io_error), mayHaveArrived});
    }
}

}  // namespace Detail

namespace {

/**
 * @brief Runs a bounded number of concurrent exchanges without an unbounded pending queue.
 */
class RequestWorkers {
public:

    /**
     * @brief Starts reusable worker threads, joining a partial group on failure.
     */
    RequestWorkers() {
        try {
            for (auto& worker : workers_) {
                worker = std::thread([this] { Run(); });
            }
        } catch (...) {
            Stop();
            throw;
        }
    }

    /**
     * @brief Stops taking requests and joins the workers at process shutdown.
     */
    ~RequestWorkers() {
        Stop();
    }

    /**
     * @brief Passes an owned request to a worker or reports saturation immediately.
     * @param request Owned request and completion callback.
     * @return Success when work was admitted, or device_or_resource_busy.
     */
    Result<void> Submit(Detail::PendingRequest request) {
        {
            const std::lock_guard lock(mutex_);
            if (stopping_) {
                return Result<void>::Failure(std::make_error_code(std::errc::operation_canceled));
            }
            if (in_flight_ == workers_.size()) {
                return Result<void>::Failure(
                    std::make_error_code(std::errc::device_or_resource_busy));
            }
            pending_.push_back(std::move(request));
            ++in_flight_;
        }
        changed_.notify_one();
        return Result<void>::Success();
    }

private:

    /**
     * @brief Waits for new work or shutdown, executing callbacks without the queue lock.
     */
    void Run() {
        std::unique_lock lock(mutex_);
        for (;;) {
            changed_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
            if (stopping_) {
                return;
            }
            {
                auto request = std::move(pending_.front());
                pending_.pop_front();
                lock.unlock();
                try {
                    request.reply_(request.Exchange(stopping_));
                } catch (...) {
                    // One application's callback must not stop delivery to other callers.
                }
            }
            lock.lock();
            --in_flight_;
        }
    }

    /**
     * @brief Wakes idle workers, cancels pending I/O and joins the workers.
     */
    void Stop() {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    /**
     * @brief Protects work handoff and the admission count.
     */
    std::mutex                         mutex_;
    std::condition_variable            changed_;
    std::deque<Detail::PendingRequest> pending_;
    std::size_t                        in_flight_ = 0;
    std::atomic<bool>                  stopping_{false};

    /**
     * @brief Workers join before the shared queue and condition variable are destroyed.
     */
    std::array<std::thread, 4> workers_;
};

/**
 * @brief Validates and admits an owned asynchronous request to the shared worker pool.
 * @param request Request contents, reply callback, deadline and optional cancellation.
 * @return Submission status. Callbacks only run after successful admission.
 */
Result<void> Submit(Detail::PendingRequest request) {
    if (!request.reply_) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (request.text_.size() > kMaxMessageSize) {
        return Result<void>::Failure(std::make_error_code(std::errc::message_size));
    }
    const Detail::IoDeadline deadline(request.deadline_, nullptr, request.cancelled_.get());
    if (const auto error = deadline.Error()) {
        return Result<void>::Failure(error);
    }
    try {
        static RequestWorkers workers;
        return workers.Submit(std::move(request));
    } catch (const std::system_error& error) {
        return Result<void>::Failure(error.code());
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
}

}  // namespace
#endif

/**
 * @brief Validates and submits a bounded, asynchronous text exchange.
 * @param endpoint Remote listener address.
 * @param request Owned text frame.
 * @param reply Completion callback invoked by a worker when admitted.
 * @param deadline Absolute time limit.
 * @return Submission status. A failed submission does not invoke the callback.
 */
Result<void> RequestTextAsync(
    [[maybe_unused]] Endpoint                       endpoint,
    [[maybe_unused]] std::string                    request,
    [[maybe_unused]] std::function<void(TextReply)> reply,
    [[maybe_unused]] Common::Deadline               deadline) {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    return Submit({std::move(endpoint), std::move(request), std::move(reply), deadline, {}});
#else
    return Result<void>::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Validates and submits a request tied to a caller's cancellation signal.
 * @param endpoint Remote listener address.
 * @param request Owned text frame.
 * @param reply Completion callback invoked by a worker when admitted.
 * @param deadline Absolute time limit.
 * @param cancellation Signal retained by the worker.
 * @return Submission status. A failed submission does not invoke the callback.
 */
Result<void> RequestTextAsync(
    [[maybe_unused]] Endpoint                       endpoint,
    [[maybe_unused]] std::string                    request,
    [[maybe_unused]] std::function<void(TextReply)> reply,
    [[maybe_unused]] Common::Deadline               deadline,
    [[maybe_unused]] const RequestCancellation&     cancellation) {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    return Submit(
        {std::move(endpoint),
         std::move(request),
         std::move(reply),
         deadline,
         cancellation.cancelled_});
#else
    return Result<void>::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

}  // namespace XOS::Ipc
