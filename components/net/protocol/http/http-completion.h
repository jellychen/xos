/**
 * @file http-completion.h
 * @brief Owns HTTP callback admission and dispatch until request completion.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_HTTP_COMPLETION_H
#define NXR_NET_PROTOCOL_HTTP_HTTP_COMPLETION_H

#include "request-callbacks.h"
#include "../../core/payload-reservation.h"

#include <cstddef>
#include <exception>
#include <future>
#include <memory>

namespace Net::Detail {

/**
 * @brief Holds one reserved HTTP callback slot from submission until dispatch completes.
 */
class HttpCompletion final : public std::enable_shared_from_this<HttpCompletion> {
public:

    /**
     * @brief Reserve a slot and take ownership of the handlers.
     * @param callbacks Handlers for this request's result.
     * @throws Error If the HTTP callback queue has reached capacity.
     */
    explicit HttpCompletion(RequestCallbacks callbacks);

    /**
     * @brief Retrieve the dispatch completion future once.
     * @return Future resolved after the handler returns.
     */
    [[nodiscard]] std::future<void> GetFuture();

    /**
     * @brief Dispatch a successful response.
     * @param response Owned result to retain through the handler invocation.
     */
    void Complete(Response response);

    /**
     * @brief Dispatch a request failure.
     * @param failure Original exception to preserve for the completion future.
     */
    void Fail(std::exception_ptr failure);

private:

    /**
     * @brief Release a handler for the opposite outcome on a callback worker.
     */
    void ReleaseUnusedCallbacks() noexcept;

    /**
     * @brief Reserve dispatch capacity for the response that the callback retains.
     * @param response Response with an owned body, headers and final URL.
     * @return True if dispatch space is available for the response.
     */
    [[nodiscard]] bool ReserveResponse(const Response& response);

    /**
     * @brief Return the callback slot and payload space before settling the completion future.
     * @param failure Callback or request exception, or null on success.
     */
    void Finish(std::exception_ptr failure);

    /**
     * @brief The request's optional handlers and the future's completion state.
     */
    RequestCallbacks callbacks_;

    /**
     * @brief Admission held while the callback or deferred handler release is outstanding.
     */
    PayloadReservation slot_;

    /**
     * @brief Promise settled after callback delivery.
     */
    std::promise<void> result_;

    /**
     * @brief Response bytes reserved until the completion is handed back to the caller.
     */
    std::size_t reserved_bytes_ = 0;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_HTTP_COMPLETION_H
