/**
 * @file http-completion.cc
 * @brief Delivers HTTP results without running application callbacks on I/O threads.
 */

#include "http-completion.h"
#include "../../core/callback-pool.h"

#include <atomic>
#include <utility>

namespace Net::Detail {
namespace {

/**
 * @brief Process-wide limit on submitted HTTP callbacks that have yet to complete.
 */
constexpr std::size_t kPendingLimit = 8192;

/**
 * @brief Counts reserved dispatch slots, including requests still in flight.
 */
std::atomic<std::size_t> callbackCount = 0;

/**
 * @brief Obtain the failure used when a response cannot fit in the dispatch budget.
 * @return Exception pointer with the HTTP callback backpressure error.
 */
std::exception_ptr PayloadBackpressure() {
    return std::make_exception_ptr(
        Error(ErrorKind::BACKPRESSURE, "HTTP callback payload budget is full"));
}

}  // namespace

/**
 * @brief Reserve a slot and take ownership of the handlers.
 * @param callbacks Handlers for this request's result.
 * @throws Error If the HTTP callback queue has reached capacity.
 */
HttpCompletion::HttpCompletion(RequestCallbacks callbacks) : callbacks_(std::move(callbacks)) {
    if (callbackCount.fetch_add(1, std::memory_order_relaxed) >= kPendingLimit) {
        callbackCount.fetch_sub(1, std::memory_order_relaxed);
        throw Error(ErrorKind::BACKPRESSURE, "HTTP callback queue reached its configured limit");
    }
}

/**
 * @brief Return this request's reserved slot to the shared admission budget.
 */
HttpCompletion::~HttpCompletion() {
    callbackCount.fetch_sub(1, std::memory_order_relaxed);
}

/**
 * @brief Retrieve the dispatch completion future once.
 * @return Future resolved after the handler returns.
 */
std::future<void> HttpCompletion::GetFuture() {
    return result_.get_future();
}

/**
 * @brief Dispatch a successful response.
 * @param response Owned result to retain through the handler invocation.
 */
void HttpCompletion::Complete(Response response) {
    if (!callbacks_.on_response_) {
        result_.set_value();
        if (callbacks_.on_error_) {
            ReleaseUnusedCallbacks();
        }
        return;
    }
    if (!ReserveResponse(response)) {
        response = {};
        Fail(PayloadBackpressure());
        return;
    }
    try {
        CallbackPool::Http().Post(
            [self = shared_from_this(), response = std::move(response)]() mutable {
                std::exception_ptr failure;
                try {
                    self->callbacks_.on_response_(response);
                } catch (...) {
                    failure = std::current_exception();
                }
                response = {};
                self->Finish(std::move(failure));
                self->callbacks_ = {};
            });
    } catch (...) {
        Finish(std::current_exception());
    }
}

/**
 * @brief Dispatch a request failure.
 * @param failure Original exception to preserve for the completion future.
 */
void HttpCompletion::Fail(std::exception_ptr failure) {
    if (!callbacks_.on_error_) {
        result_.set_exception(std::move(failure));
        if (callbacks_.on_response_) {
            ReleaseUnusedCallbacks();
        }
        return;
    }
    const Response* response = nullptr;
    try {
        std::rethrow_exception(failure);
    } catch (const Error& error) {
        response = error.GetResponse();
    } catch (...) {
        // Other exception types carry no Net response payload.
    }
    if (response && !ReserveResponse(*response)) {
        failure = PayloadBackpressure();
    }

    try {
        CallbackPool::Http().Post([self    = shared_from_this(),
                                   failure = std::move(failure)]() mutable {
            try {
                try {
                    std::rethrow_exception(failure);
                } catch (const Error& error) {
                    self->callbacks_.on_error_(error);
                } catch (const std::invalid_argument& error) {
                    self->callbacks_.on_error_(Error(ErrorKind::INVALID_REQUEST, error.what()));
                } catch (const std::exception& error) {
                    self->callbacks_.on_error_(Error(ErrorKind::TRANSPORT, error.what()));
                } catch (...) {
                    self->callbacks_.on_error_(Error(ErrorKind::TRANSPORT, "HTTP request failed"));
                }
            } catch (...) {
                failure = std::current_exception();
            }
            self->Finish(std::move(failure));
            self->callbacks_ = {};
        });
    } catch (...) {
        Finish(std::current_exception());
    }
}

/**
 * @brief Release a handler for the opposite outcome on a callback worker.
 */
void HttpCompletion::ReleaseUnusedCallbacks() noexcept {
    // A handler can own a client whose destructor waits for further I/O.
    try {
        CallbackPool::Http().Post([self = shared_from_this()] { self->callbacks_ = {}; });
    } catch (...) {
        // The request result is already published even if cleanup could not be queued.
    }
}

/**
 * @brief Reserve dispatch capacity for the response that the callback retains.
 * @param response Response with an owned body, headers and final URL.
 * @return True if dispatch space is available for the response.
 */
bool HttpCompletion::ReserveResponse(const Response& response) {
    auto bytes = response.body_.size() + response.url_.size();
    for (const auto& [name, value] : response.headers_) {
        bytes += sizeof(Headers::value_type) + name.size() + value.size();
    }
    if (!CallbackPool::Http().TryReservePayload(bytes)) {
        return false;
    }
    reserved_bytes_ = bytes;
    return true;
}

/**
 * @brief Release reserved payload space and settle the completion future.
 * @param failure Callback or request exception, or null on success.
 */
void HttpCompletion::Finish(std::exception_ptr failure) {
    CallbackPool::Http().ReleasePayload(std::exchange(reserved_bytes_, 0));
    if (failure) {
        result_.set_exception(std::move(failure));
    } else {
        result_.set_value();
    }
}

}  // namespace Net::Detail
