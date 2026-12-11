/**
 * @file number-list.cc
 * @brief Scanning and validation for SVG numeric attributes.
 */

#include "number-list.h"

#include "../core/failure.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <stdexcept>

namespace XOS::Picasso::Detail {

/**
 * @brief Removes whitespace bordering an attribute value.
 * @param text Entire attribute value.
 * @return Non-whitespace portion.
 */
std::string_view TrimSvg(std::string_view text) noexcept {
    while (!text.empty() && IsSvgSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsSvgSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/**
 * @brief Delivers an SVG input error through Picasso's error policy.
 * @param message Error diagnostic with static storage.
 */
void InvalidSvg(const char* message) {
    Fail<std::invalid_argument>(message);
}

/**
 * @brief Borrows the attribute being parsed.
 * @param text Borrowed input.
 */
NumberList::NumberList(std::string_view text) noexcept : text_(text) {
}

/**
 * @brief Checks for any non-whitespace token.
 * @return True after reaching the end of input.
 */
bool NumberList::Empty() noexcept {
    while (!text_.empty() && IsSvgSpace(text_.front())) {
        text_.remove_prefix(1);
    }
    return text_.empty();
}

/**
 * @brief Detects an operand that continues a path command or numeric list.
 * @return True for a digit, sign, period or comma prefix.
 */
bool NumberList::HasNumber() noexcept {
    if (Empty()) {
        return false;
    }
    const char character = text_.front();
    return (character >= '0' && character <= '9') || character == '+' || character == '-' ||
           character == '.' || character == ',';
}

/**
 * @brief Consumes the optional SVG list separator before an operand.
 */
void NumberList::SkipSeparator() {
    if (!Empty() && text_.front() == ',') {
        if (!separator_allowed_) {
            InvalidSvg("SVG contains a misplaced comma");
        }
        text_.remove_prefix(1);
        static_cast<void>(Empty());
    }
}

/**
 * @brief Parses one decimal or scientific-notation value.
 * @return Finite number in input units.
 */
double NumberList::Read() {
    SkipSeparator();
    const bool negative = text_.starts_with('-');
    if (negative || text_.starts_with('+')) {
        text_.remove_prefix(1);
    }
    /**
     * @brief Checks a numeric token byte without consulting the system locale.
     * @param byte Byte in the attribute.
     * @return Whether the byte is an ASCII digit.
     */
    const auto    isDigit   = [](char byte) { return byte >= '0' && byte <= '9'; };
    std::uint64_t mantissa  = 0;
    int           kept      = 0;
    int           discarded = 0;
    int           fraction  = 0;
    bool          hasDigits = false;

    /*
     * Keep up to 19 significant digits in an integer accumulator. The missing
     * powers of ten are applied after combining decimal position and exponent.
     */
    for (const bool fractional : {false, true}) {
        if (fractional) {
            if (!text_.starts_with('.')) {
                break;
            }
            text_.remove_prefix(1);
        }
        while (!text_.empty() && isDigit(text_.front())) {
            const auto digit = static_cast<unsigned>(text_.front() - '0');
            text_.remove_prefix(1);
            hasDigits = true;
            fraction += fractional;
            if (digit != 0 || kept != 0) {
                if (kept < 19) {
                    mantissa = mantissa * 10 + digit;
                    ++kept;
                } else {
                    ++discarded;
                }
            }
        }
    }
    if (!hasDigits) {
        InvalidSvg("SVG expected a decimal number");
    }
    int exponent = 0;
    if (text_.starts_with('e') || text_.starts_with('E')) {
        text_.remove_prefix(1);
        const bool decreasing = text_.starts_with('-');
        if (decreasing || text_.starts_with('+')) {
            text_.remove_prefix(1);
        }
        if (text_.empty() || !isDigit(text_.front())) {
            InvalidSvg("SVG expected digits in a scientific exponent");
        }
        constexpr int kMaxExponent = 32000000;
        while (!text_.empty() && isDigit(text_.front())) {
            exponent = std::min(kMaxExponent, exponent * 10 + (text_.front() - '0'));
            text_.remove_prefix(1);
        }
        if (decreasing) {
            exponent = -exponent;
        }
    }
    separator_allowed_ = true;
    if (mantissa == 0) {
        return negative ? -0.0 : 0.0;
    }

    const int        scale          = exponent + discarded - fraction;
    constexpr double kSmallPowers[] = {
        1.0,
        10.0,
        100.0,
        1000.0,
        10000.0,
        100000.0,
        1000000.0,
        10000000.0,
        100000000.0,
        1000000000.0,
    };
    double result = static_cast<double>(mantissa);
    if (scale >= 0 && scale < 10) {
        result *= kSmallPowers[scale];
    } else if (scale >= -9 && scale < 0) {
        result /= kSmallPowers[-scale];
    } else if (scale < -308) {
        /*
         * Delay the smallest power so the result can retain IEEE subnormal values
         * when the mantissa is large enough to offset a very small exponent.
         */
        result = scale < -343 ? 0.0 : (result * std::pow(10.0, scale + 308)) * 1e-308;
    } else {
        result *= std::pow(10.0, scale);
    }
    if (!std::isfinite(result)) {
        InvalidSvg("SVG expected a finite number");
    }
    return negative ? -result : result;
}

/**
 * @brief Reads two consecutive coordinates with SVG list separators.
 * @return The horizontal and vertical coordinates in source order.
 */
Point NumberList::ReadPoint() {
    return {Read(), Read()};
}

/**
 * @brief Reads one arc flag even when there is no separator between flags.
 * @return True for 1 and false for 0.
 */
bool NumberList::ReadFlag() {
    SkipSeparator();
    if (text_.empty() || (text_.front() != '0' && text_.front() != '1')) {
        InvalidSvg("SVG arc flag must be 0 or 1");
    }
    const bool value   = text_.front() == '1';
    separator_allowed_ = true;
    text_.remove_prefix(1);
    return value;
}

/**
 * @brief Reads a path command with no preceding comma.
 * @return The command byte, preserving its case.
 */
char NumberList::ReadCommand() {
    if (Empty()) {
        InvalidSvg("SVG expected a path command");
    }
    const char command = text_.front();
    separator_allowed_ = false;
    text_.remove_prefix(1);
    return command;
}

/**
 * @brief Rejects trailing text after the expected values.
 */
void NumberList::RequireEnd() {
    if (!Empty()) {
        InvalidSvg("SVG attribute contains unexpected trailing input");
    }
}

}
