/**
 * @file http-request.h
 * @brief Describes an HTTP request delivered to a handler.
 */

#ifndef XOS_SERVICE_HTTP_REQUEST_H
#define XOS_SERVICE_HTTP_REQUEST_H

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Service {

/**
 * @brief An owned HTTP request with normalized header names.
 */
struct HttpRequest {
    std::string method_;   ///< Request method, such as GET or POST.
    std::string target_;   ///< Request target, including any query string.
    std::string version_;  ///< HTTP/1.0 or HTTP/1.1.
    std::vector<std::pair<std::string, std::string>> headers_;  ///< Lowercase names in wire order.
    std::string body_;  ///< Decoded request bytes, which can contain NUL.

    /**
     * @brief Borrow the first value of a header.
     * @param name Lowercase ASCII header name.
     * @return Value valid for the lifetime of the request, or an empty view.
     */
    [[nodiscard]] std::string_view GetHeader(std::string_view name) const noexcept;
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_HTTP_REQUEST_H
