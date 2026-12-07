/**
 * @file http-fields.cc
 * @brief Compares and validates HTTP header fields.
 */

#include "http-fields.h"
#include <common/strings/ascii.h>

#include <algorithm>
#include <stdexcept>

namespace Net::Detail {

/**
 * @brief Compare header names using ASCII case folding.
 * @param first First HTTP header field name.
 * @param second Second HTTP header field name.
 * @return True if both names match ignoring ASCII case.
 */
bool SameHeaderName(std::string_view first, std::string_view second) noexcept {
    return XOS::Common::EqualsIgnoreAsciiCase(first, second);
}

/**
 * @brief Locate the first matching header field.
 * @param headers Header list to search or update.
 * @param name HTTP field name.
 * @return Iterator to the matching field or the end iterator.
 */
Headers::const_iterator FindHeader(const Headers& headers, std::string_view name) noexcept {
    return std::find_if(headers.begin(), headers.end(),
                        [name](const auto& header) { return SameHeaderName(header.first, name); });
}

void ValidateHeader(std::string_view name, std::string_view value) {
    constexpr std::string_view kHeaderToken =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!#$%&'*+-.^_`|~";
    if (name.empty() || name.find_first_not_of(kHeaderToken) != std::string::npos ||
        std::any_of(value.begin(), value.end(), [](unsigned char byte) {
            return (byte < 0x20 && byte != '\t') || byte == 0x7f;
        })) {
        throw std::invalid_argument("Invalid HTTP request header");
    }

}

}  // namespace Net::Detail
