/**
 * @file headers.h
 * @brief Ordered HTTP header fields, including repeated fields.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_HEADERS_H
#define NXR_NET_PROTOCOL_HTTP_HEADERS_H

#include <string>
#include <utility>
#include <vector>

namespace Net {

using Headers = std::vector<std::pair<std::string, std::string>>;

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_HEADERS_H
