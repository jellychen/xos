/**
 * @file client-options.h
 * @brief Defaults and session settings for an HTTP client.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_CLIENT_OPTIONS_H
#define NXR_NET_PROTOCOL_HTTP_CLIENT_OPTIONS_H

#include "headers.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>

namespace Net {

/**
 * @brief Connection defaults and cookie storage for one HTTP session.
 */
struct ClientOptions {
    /**
     * @brief Prefix for relative request paths.
     */
    std::string base_url_;

    /**
     * @brief Default request headers.
     */
    Headers headers_;

    /**
     * @brief Empty keeps cookies in memory.
     */
    std::filesystem::path cookie_file_;

    /**
     * @brief Total HTTP deadline in milliseconds, including queue time.
     */
    std::chrono::milliseconds timeout_{30000};

    /**
     * @brief DNS, TCP and TLS connection timeout in milliseconds.
     */
    std::chrono::milliseconds connect_timeout_{10000};

    /**
     * @brief Maximum active transfers admitted for this HTTP client.
     */
    std::size_t max_concurrent_requests_ = 8;

    /**
     * @brief Whether to follow HTTP redirects.
     */
    bool follow_redirects_ = true;

    /**
     * @brief Whether a final non-2xx status is an error.
     */
    bool throw_on_http_error_ = true;

    /**
     * @brief Optional PEM CA bundle for HTTPS.
     */
    std::filesystem::path ca_file_;

    /**
     * @brief Positive limit on HTTP requests and cookie commands waiting for admission.
     */
    std::size_t max_pending_operations_ = 1024;

    /**
     * @brief Maximum total body bytes retained by queued requests for this client.
     */
    std::size_t max_pending_request_body_bytes_ = 64 * 1024 * 1024;

    /**
     * @brief Maximum accepted request body size in bytes. Zero permits only empty bodies.
     */
    std::size_t max_request_body_bytes_ = 32 * 1024 * 1024;

    /**
     * @brief Maximum decoded HTTP response body size in bytes. Zero permits only empty bodies.
     */
    std::size_t max_response_body_bytes_ = 32 * 1024 * 1024;

    /**
     * @brief Positive limit on total response header bytes, including redirects and trailers.
     */
    std::size_t max_response_header_bytes_ = 256 * 1024;

    /**
     * @brief Allow redirects to a different origin. Only enable for trusted redirect targets.
     */
    bool allow_cross_origin_redirects_ = false;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_CLIENT_OPTIONS_H
