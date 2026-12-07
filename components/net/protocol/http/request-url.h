/**
 * @file request-url.h
 * @brief Internal HTTP URL validation, base path resolution and query construction.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_REQUEST_URL_H
#define NXR_NET_PROTOCOL_HTTP_REQUEST_URL_H

#include "query-params.h"

#include <optional>
#include <string>

namespace Net::Detail {

struct HttpRedirect {
    std::string url;
    bool same_origin;
};

/**
 * @brief Resolve a Location value and reject a disallowed origin or HTTPS downgrade.
 * @param current Current absolute HTTP(S) URL.
 * @param location Absolute or relative Location field value.
 * @param allowCrossOrigin Whether a different origin is permitted.
 * @return Resolved URL without user information, or empty if the target is disallowed.
 * @throws std::invalid_argument If the redirect URL cannot be parsed.
 */
[[nodiscard]] std::optional<HttpRedirect> ResolveHttpRedirect(
    const std::string& current, const std::string& location, bool allowCrossOrigin);

/**
 * @brief Validate an HTTP base URL and normalize its trailing slash.
 * @param url Absolute URL or request path accepted by this operation.
 * @return Validated base prefix or an empty string for absolute-only requests.
 * @throws std::invalid_argument If the base cannot prefix HTTP(S) requests.
 */
std::string NormalizeBaseUrl(const std::string& url);

/**
 * @brief Resolve a request URL and append percent-encoded query values.
 * @param base Normalized base URL for joining relative paths.
 * @param url Absolute URL or request path accepted by this operation.
 * @param params Ordered query names and values to append.
 * @return Resolved and encoded absolute HTTP(S) URL.
 * @throws std::invalid_argument If the URL cannot be resolved as an HTTP(S) request.
 */
std::string RequestUrl(const std::string& base, const std::string& url, const QueryParams& params);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_REQUEST_URL_H
