/**
 * @file request-future.h
 * @brief Holds a result promised by a location operation.
 */

#ifndef XOS_LOCATION_REQUEST_FUTURE_H
#define XOS_LOCATION_REQUEST_FUTURE_H

#include "error.h"
#include "thread-model.h"

#include "common/types/result.h"

#include <memory>
#include <optional>
#include <utility>

#if XOS_LOCATION_HAS_THREADS
#include <condition_variable>
#include <mutex>
#endif

namespace XOS::Location {

template <class Value>
class RequestFuture;

namespace Detail {

/**
 * @brief Owns a result until all futures and its completion callback release it.
 * @tparam Value Successful result payload.
 */
template <class Value>
struct RequestCompletion {
#if XOS_LOCATION_HAS_THREADS
    /**
     * @brief Protects publication and wakes native threads waiting for completion.
     */
    std::mutex              mutex_;
    std::condition_variable ready_;
#endif

    /**
     * @brief Result initialized once by the producer.
     */
    std::optional<Common::Result<Value, Error>> result_;
};

/**
 * @brief Turn callback-based submission into a future without waiting for the producer.
 * @tparam Value Successful result payload.
 * @tparam Submit Submission callable accepting the future's resolver.
 * @param submit Function that schedules the operation and owns its resolver.
 * @return Future for the promised result.
 * @throws std::bad_alloc If the promise state cannot be allocated.
 */
template <class Value, class Submit>
RequestFuture<Value> MakeFuture(Submit submit) {
    const auto completion = std::make_shared<RequestCompletion<Value>>();
    submit([completion](Common::Result<Value, Error> result) {
#if XOS_LOCATION_HAS_THREADS
        const std::lock_guard lock(completion->mutex_);
#endif
        // Once published, a result remains immutable for every copy of the future.
        if (completion->result_) {
            return;
        }
        completion->result_.emplace(std::move(result));
#if XOS_LOCATION_HAS_THREADS
        completion->ready_.notify_all();
#endif
    });
    return RequestFuture<Value>(completion);
}

}  // namespace Detail

/**
 * @brief Owns shared access to one asynchronous location result.
 * @tparam Value Successful result payload.
 * @details Destroying or copying a future never blocks or cancels the request.
 */
template <class Value>
class RequestFuture {
public:

    /**
     * @brief Check whether the result is ready to retrieve.
     * @return True after publication and false for a moved-from future.
     */
    [[nodiscard]] bool IsReady() const noexcept {
        if (!completion_) {
            return false;
        }
#if XOS_LOCATION_HAS_THREADS
        const std::lock_guard lock(completion_->mutex_);
#endif
        return completion_->result_.has_value();
    }

    /**
     * @brief Retrieve the result, waiting on native threaded builds if needed.
     * @return A copy, INVALID_ARGUMENT for a moved-from future, or WOULD_BLOCK while the browser
     *          event loop still needs to run.
     */
    [[nodiscard]] Common::Result<Value, Error> Get() const {
        if (!completion_) {
            return Common::Result<Value, Error>::Failure(Error::INVALID_ARGUMENT);
        }
#if XOS_LOCATION_HAS_THREADS
        std::unique_lock lock(completion_->mutex_);
#endif
#if XOS_LOCATION_CAN_WAIT
        completion_->ready_.wait(lock, [this] { return completion_->result_.has_value(); });
#else
        if (!completion_->result_) {
            return Common::Result<Value, Error>::Failure(Error::WOULD_BLOCK);
        }
#endif
        return *completion_->result_;
    }

private:

    template <class T, class Submit>
    friend RequestFuture<T> Detail::MakeFuture(Submit submit);

    /**
     * @brief Construct a future from the producer's shared state.
     * @param completion Promise state retained until delivery.
     */
    explicit RequestFuture(
        const std::shared_ptr<Detail::RequestCompletion<Value>>& completion) noexcept
        : completion_(completion) {
    }

    /**
     * @brief Owns the state also held by the asynchronous producer.
     */
    std::shared_ptr<Detail::RequestCompletion<Value>> completion_;
};

}  // namespace XOS::Location

#endif  // XOS_LOCATION_REQUEST_FUTURE_H
