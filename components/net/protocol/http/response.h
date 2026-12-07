/**
 * @file response.h
 * @brief Status, headers, body and final URL from an HTTP response.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_RESPONSE_H
#define NXR_NET_PROTOCOL_HTTP_RESPONSE_H

#include "headers.h"
#include <common/types/value.h>

#include <string>
#include <string_view>

namespace Net {

/**
 * @brief An owning response value, including final headers and body bytes.
 */
struct Response {
    /**
     * @brief Final HTTP status code.
     */
    long status_ = 0;

    /**
     * @brief Configured header fields.
     */
    Headers headers_;

    /**
     * @brief Owned response or request bytes.
     */
    std::string body_;

    /**
     * @brief Owned URL text.
     */
    std::string url_;

    /**
     * @brief Borrow the first case-insensitive header match.
     * @param name HTTP field name.
     * @return Field value, or an empty view if absent.
     */
    [[nodiscard]] std::string_view Header(std::string_view name) const noexcept;

    /** @brief Parse the complete response body as JSON. Throws Error on invalid JSON. */
    [[nodiscard]] XOS::Common::Value Json() const;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_RESPONSE_H
