/**
 * @file decimal-units.cc
 * @brief Implements bounded integer conversion for exact decimal edits and stepping.
 */

#include "decimal-units.h"

#include <array>
#include <charconv>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Return a power of ten without going through floating point.
 * @param decimals Supported fractional digit count.
 * @return Number of units per whole number.
 */
std::int64_t GetDecimalScale(unsigned decimals) noexcept {
    std::int64_t scale = 1;
    for (unsigned index = 0; index < decimals; ++index) {
        scale *= 10;
    }
    return scale;
}

/**
 * @brief Parse a complete decimal with a bounded accumulator and exact decimal rounding.
 * @param text Original signed decimal token.
 * @param decimals Supported fractional digit count.
 * @return Parsed units, a signed overflow sentinel, or no value for incomplete input.
 */
std::optional<std::int64_t> ParseDecimalUnits(std::string_view text, unsigned decimals) noexcept {
    const bool negative = text.starts_with('-');
    if (negative || text.starts_with('+')) {
        text.remove_prefix(1);
    }
    std::int64_t units  = 0;
    const auto   append = [&](int digit) {
        units =
            units > (kDecimalUnitLimit - digit) / 10 ? kDecimalUnitLimit + 1 : units * 10 + digit;
    };
    bool     hasDigit   = false;
    bool     fractional = false;
    unsigned kept       = 0;
    int      roundDigit = -1;

    for (const char unit : text) {
        if (unit == '.' && !fractional) {
            fractional = true;
            continue;
        }
        if (unit < '0' || unit > '9') {
            return {};
        }
        hasDigit        = true;
        const int digit = unit - '0';
        if (!fractional || kept < decimals) {
            append(digit);
            kept += fractional;
        } else if (roundDigit < 0) {
            roundDigit = digit;
        }
    }
    if (!hasDigit) {
        return {};
    }
    for (; kept < decimals; ++kept) {
        append(0);
    }
    if (roundDigit >= 5 && units <= kDecimalUnitLimit) {
        ++units;
    }
    return negative ? -units : units;
}

/**
 * @brief Quantize the shortest decimal representation, including decimal ties.
 * @param number Value to quantize.
 * @param decimals Supported fractional digit count.
 * @return Fixed units or no value outside the supported range.
 */
std::optional<std::int64_t> ToDecimalUnits(double number, unsigned decimals) noexcept {
    if (!std::isfinite(number) || std::abs(number) > kDecimalUnitLimit) {
        return {};
    }

    /*
     * Values smaller than a quarter unit round to zero without printing a long subnormal string.
     */
    if (std::abs(number) < 0.25 / static_cast<double>(GetDecimalScale(decimals))) {
        return 0;
    }
    std::array<char, 48> buffer{};
    const auto           result = std::to_chars(
        buffer.data(), buffer.data() + buffer.size(), number, std::chars_format::fixed);
    if (result.ec != std::errc{}) {
        return {};
    }
    const auto units = ParseDecimalUnits(std::string_view(buffer.data(), result.ptr), decimals);
    return units && std::abs(*units) <= kDecimalUnitLimit ? units : std::nullopt;
}

/**
 * @brief Format an exact fixed-point number with the requested trailing precision.
 * @param units Signed fixed-point coefficient within the supported range.
 * @param decimals Supported fractional digit count.
 * @return Formatted ASCII text.
 */
std::string FormatDecimalUnits(std::int64_t units, unsigned decimals) {
    std::array<char, 32> buffer{};
    auto*                output = buffer.data();
    const auto           unit   = units < 0 ? -units : units;
    const auto           scale  = GetDecimalScale(decimals);
    if (units < 0) {
        *output++ = '-';
    }
    output = std::to_chars(output, buffer.data() + buffer.size(), unit / scale).ptr;
    if (decimals != 0) {
        *output++     = '.';
        auto fraction = unit % scale;
        for (auto digit = decimals; digit > 0; --digit) {
            output[digit - 1] = static_cast<char>('0' + fraction % 10);
            fraction /= 10;
        }
        output += decimals;
    }
    return std::string(buffer.data(), output);
}

}
