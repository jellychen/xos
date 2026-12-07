/**
 * @file request-callbacks.h
 * @brief Completion handlers for an asynchronous HTTP request.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_REQUEST_CALLBACKS_H
#define NXR_NET_PROTOCOL_HTTP_REQUEST_CALLBACKS_H

#include "../../core/error.h"
#include "response.h"

#include <functional>

namespace Net {

/**
 * @brief Optional response and error handlers run on the single shared Net callback thread.
 *
 * Handler arguments are borrowed until the callback returns. Immediate submission failures,
 * including a full dispatch queue, are reported by the submitting call.
 */
struct RequestCallbacks {
    /**
     * @brief Receives the completed response according to the request's HTTP status policy.
     */
    std::function<void(const Response&)> on_response_;

    /**
     * @brief Receives the request error, including an HTTP error response when available.
     */
    std::function<void(const Error&)> on_error_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_REQUEST_CALLBACKS_H
