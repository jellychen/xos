/**
 * @file integer-parse.h
 * @brief C locale integer parsing for byte and wide strings on both word sizes.
 */

#ifndef MINIOS_USER_INTEGER_PARSE_H
#define MINIOS_USER_INTEGER_PARSE_H

#include "user/include/errno.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Precomputes multiplication bounds without a runtime division helper.
 */
template <typename Unsigned>
struct RadixLimits {
    /**
     * @brief Largest accumulator safe to multiply by each radix.
     */
    Unsigned quotient_[37]{};

    /**
     * @brief Leaves the two unsupported radices unused.
     */
    consteval RadixLimits() noexcept {
        for (unsigned base = 2; base <= 36; ++base) {
            quotient_[base] = static_cast<Unsigned>(-1) / base;
        }
    }
};

/**
 * @brief Decodes one code point in the C locale.
 * @param byte Whole input value without narrowing wide characters.
 * @return Digit value or 36 for a non-digit.
 */
[[nodiscard]] inline unsigned Digit(unsigned byte) noexcept {
    if (byte >= '0' && byte <= '9') {
        return byte - '0';
    }

    if (byte >= 'A' && byte <= 'Z') {
        return byte - 'A' + 10;
    }

    if (byte >= 'a' && byte <= 'z') {
        return byte - 'a' + 10;
    }

    return 36;
}

/**
 * @brief Consumes the entire digit sequence even when its magnitude overflows.
 * @param text Original string, retained for the no-conversion case.
 * @param end Optional first unconsumed position.
 * @param base Explicit radix or zero to detect it.
 * @return Converted or saturated integer.
 */
template <typename Result, typename Unsigned, typename Character>
[[nodiscard]] Result ParseInteger(const Character* text, Character** end, int base) noexcept {
    static constexpr RadixLimits<Unsigned> kLimits{};
    constexpr Unsigned                     kMaximum      = static_cast<Unsigned>(-1);
    constexpr bool                         kSignedResult = Result(-1) < Result(0);
    constexpr Unsigned                     kPositive     = kSignedResult ? kMaximum >> 1 : kMaximum;

    if (base != 0 && (base < 2 || base > 36)) {
        errno = EINVAL;
        return 0;
    }

    /*
     * The C locale recognizes exactly the six portable white-space characters.
     * Narrowing a wide value first could turn U+0120 into a space.
     */
    const Character* cursor = text;
    while (*cursor == ' ' || (*cursor >= '\t' && *cursor <= '\r')) {
        ++cursor;
    }

    const bool negative = *cursor == '-';
    if (negative || *cursor == '+') {
        ++cursor;
    }

    if ((base == 0 || base == 16) && cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X') &&
        Digit(cursor[2]) < 16) {
        cursor += 2;
        base = 16;
    } else if (base == 0) {
        base = *cursor == '0' ? 8 : 10;
    }

    const Character* first    = cursor;
    const auto       radix    = static_cast<unsigned>(base);
    const Unsigned   limit    = kPositive + (negative && kSignedResult);
    const Unsigned   cutoff   = kLimits.quotient_[radix];
    Unsigned         value    = 0;
    bool             overflow = false;
    for (;; ++cursor) {
        const unsigned digit = Digit(*cursor);
        if (digit >= radix) {
            break;
        }

        if (!overflow) {
            overflow = value > cutoff;
            if (!overflow) {
                value *= radix;
                overflow = value > limit - digit;
                value += digit;
            }
        }
    }

    if (end) {
        *end = const_cast<Character*>(first == cursor ? text : cursor);
    }

    if (overflow) {
        errno = ERANGE;
        value = limit;
    }

    /*
     * Negate in unsigned arithmetic to represent the signed minimum safely.
     */
    if (negative && (kSignedResult || !overflow)) {
        value = Unsigned(0) - value;
    }

    return static_cast<Result>(value);
}

}  // namespace XOS::MiniOS::Detail

#endif
