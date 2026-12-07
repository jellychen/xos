/**
 * @file query-params.h
 * @brief Ordered query parameters, including repeated keys.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_QUERY_PARAMS_H
#define NXR_NET_PROTOCOL_HTTP_QUERY_PARAMS_H

#include <string>
#include <utility>
#include <vector>

namespace Net {

using QueryParams = std::vector<std::pair<std::string, std::string>>;

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_QUERY_PARAMS_H
