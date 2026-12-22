#ifndef NXR_NET_PROTOCOL_HTTP_JSON_H
#define NXR_NET_PROTOCOL_HTTP_JSON_H

#include "common/types/value.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Net {
namespace Detail {

/** @brief Convert an initializer into a value in the existing JSON tree. */
class JsonInitializer final {
public:
    JsonInitializer(XOS::Common::Value value) : value_(std::move(value)) {}
    JsonInitializer(std::nullptr_t) noexcept {}
    template <std::same_as<bool> Boolean>
    JsonInitializer(Boolean value) noexcept : value_(value) {}
    JsonInitializer(std::string value) noexcept : value_(std::move(value)) {}
    JsonInitializer(std::string_view value) : value_(std::string(value)) {}
    JsonInitializer(const char* value) : value_(value ? XOS::Common::Value(value) : XOS::Common::Value()) {}

    template <std::integral Integer> requires (!std::same_as<Integer, bool>)
    JsonInitializer(Integer value) {
        if constexpr (std::numeric_limits<Integer>::digits > std::numeric_limits<std::int64_t>::digits) {
            if (value > static_cast<Integer>((std::numeric_limits<std::int64_t>::max)())) {
                throw std::out_of_range("JSON integer is outside the signed 64-bit range");
            }
            if constexpr (std::signed_integral<Integer>) {
                if (value < static_cast<Integer>((std::numeric_limits<std::int64_t>::min)())) {
                    throw std::out_of_range("JSON integer is outside the signed 64-bit range");
                }
            }
        }
        value_ = XOS::Common::Value(static_cast<std::int64_t>(value));
    }

    template <std::floating_point Number>
    JsonInitializer(Number value) {
        if constexpr (std::numeric_limits<Number>::max_exponent > std::numeric_limits<double>::max_exponent) {
            constexpr auto limit = static_cast<Number>((std::numeric_limits<double>::max)());
            if (value < -limit || value > limit) {
                throw std::out_of_range("JSON number is outside the double range");
            }
        }
        value_ = XOS::Common::Value(static_cast<double>(value));
    }

    [[nodiscard]] const XOS::Common::Value& Value() const noexcept { return value_; }

private:
    XOS::Common::Value value_;
};

}  // namespace Detail

/** @brief Build an owning JSON object from strings, numbers, booleans, null and nested values. */
[[nodiscard]] XOS::Common::Value JsonObject(
    std::initializer_list<std::pair<std::string, Detail::JsonInitializer>> fields);

/** @brief Build an owning JSON array in the given order. */
[[nodiscard]] XOS::Common::Value JsonArray(std::initializer_list<Detail::JsonInitializer> items);

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_JSON_H
