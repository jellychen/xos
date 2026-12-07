/**
 * @file response.cc
 * @brief Looks up response fields with case-insensitive names.
 */

#include "response.h"
#include "http-fields.h"
#include "../../core/error.h"

#include <common/json/codec.h>
#include <utility>

namespace Net {

/**
 * @brief Borrow the first case-insensitive header match.
 * @param name HTTP field name.
 * @return Field value, or an empty view if absent.
 */
std::string_view Response::Header(std::string_view name) const noexcept {
    const auto header = Detail::FindHeader(headers_, name);
    return header == headers_.end() ? std::string_view{} : std::string_view{header->second};
}

XOS::Common::Value Response::Json() const {
    auto result = XOS::Common::ParseJson(body_);
    if (!result) {
        const auto& error = result.GetError();
        throw Error(ErrorKind::INVALID_RESPONSE, "Invalid JSON response at byte " +
            std::to_string(error.offset_) + ": " + std::string(error.message_));
    }
    return std::move(result).GetValue();
}

}  // namespace Net
