/**
 * @file request-options.h
 * @brief Query parameters and per-request overrides.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_REQUEST_OPTIONS_H
#define NXR_NET_PROTOCOL_HTTP_REQUEST_OPTIONS_H

#include "../../core/stop-token.h"
#include "headers.h"
#include "query-params.h"

#include <chrono>
#include <cstddef>
#include <optional>

namespace Net {

/**
 * @brief Headers, query parameters and optional overrides for a single HTTP request.
 */
struct RequestOptions {
    /**
     * @brief Overrides matching client headers by name.
     */
    Headers headers_;

    /**
     * @brief Values to encode and append to the URL.
     */
    QueryParams params_;

    /**
     * @brief Per-request total deadline in milliseconds, or the client default when absent.
     */
    std::optional<std::chrono::milliseconds> timeout_;

    /**
     * @brief Per-request redirect policy, or the client default when absent.
     */
    std::optional<bool> follow_redirects_;

    /**
     * @brief Per-request HTTP status policy, or the client default when absent.
     */
    std::optional<bool> throw_on_http_error_;

    /**
     * @brief Decoded response body limit in bytes, or the client default when absent.
     */
    std::optional<std::size_t> max_response_body_bytes_;

    /**
     * @brief Optional caller-owned cancellation signal for a queued or active HTTP request.
     */
    Net::StopToken stop_token_;

    /**
     * @brief Override the client's cross-origin redirect policy for this request.
     */
    std::optional<bool> allow_cross_origin_redirects_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_REQUEST_OPTIONS_H
