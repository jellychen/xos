/**
 * @file http-response.h
 * @brief Describes a complete HTTP response returned by an application.
 */

#ifndef XOS_SERVICE_HTTP_RESPONSE_H
#define XOS_SERVICE_HTTP_RESPONSE_H

#include <string>
#include <utility>
#include <vector>

namespace XOS::Service {

/**
 * @brief An owned response. Default initialization produces an empty 200 response.
 */
struct HttpResponse {
    std::string body_;          ///< Outgoing bytes, omitted on HEAD and bodyless status codes.
    unsigned    status_ = 200;  ///< Final HTTP status code between 200 and 599.
    std::vector<std::pair<std::string, std::string>> headers_;  ///< Extra response fields.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_HTTP_RESPONSE_H
