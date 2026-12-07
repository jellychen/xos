/**
 * @file http-fields.h
 * @brief Internal utilities for ASCII HTTP field names.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_HTTP_FIELDS_H
#define NXR_NET_PROTOCOL_HTTP_HTTP_FIELDS_H

#include "headers.h"

#include <string_view>

namespace Net::Detail {

/**
 * @brief Compare header names using ASCII case folding.
 * @param first First HTTP header field name.
 * @param second Second HTTP header field name.
 * @return True if both names match ignoring ASCII case.
 */
bool SameHeaderName(std::string_view first, std::string_view second) noexcept;

/**
 * @brief Locate the first matching header field.
 * @param headers Header list to search or update.
 * @param name HTTP field name.
 * @return Iterator to the matching field or the end iterator.
 */
Headers::const_iterator FindHeader(const Headers& headers, std::string_view name) noexcept;

/**
 * @brief Reject a malformed outgoing HTTP field.
 * @param name HTTP field name.
 * @param value Option value, header value or URL string to process.
 * @throws std::invalid_argument If the name or value is malformed.
 */
void ValidateHeader(std::string_view name, std::string_view value);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_HTTP_FIELDS_H
