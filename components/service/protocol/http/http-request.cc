/**
 * @file http-request.cc
 * @brief Implements header lookup for HTTP requests.
 */

#include "../../service.h"

namespace XOS::Service {

/**
 * @brief Look up the first value for a normalized header name.
 * @param name Lowercase ASCII header name.
 * @return Borrowed value or an empty view.
 */
std::string_view HttpRequest::GetHeader(std::string_view name) const noexcept {
    for (const auto& [key, value] : headers_) {
        if (key == name) {
            return value;
        }
    }
    return {};
}

}  // namespace XOS::Service
