/**
 * @file integer.cc
 * @brief Integer conversion for the native ILP32 and LP64 user libraries.
 */

#include "user/include/stdlib.h"

#include "user/include/ctype.h"
#include "user/include/errno.h"

namespace {

/**
 * @brief Precomputes multiplication bounds without a runtime division helper.
 */
template <typename Unsigned>
struct RadixLimits {
    /**
     * @brief Largest accumulator safe to multiply by each radix.
     */
    Unsigned quotient[37]{};

    /**
     * @brief Leaves the two unsupported radices unused.
     */
    consteval RadixLimits() noexcept {
        for (unsigned base = 2; base <= 36; ++base) {
            quotient[base] = static_cast<Unsigned>(-1) / base;
        }
    }
};

/**
 * @brief Decodes one input byte in the C locale.
 * @param byte Unsigned input byte.
 * @return Digit value or 36 for a non-digit.
 */
unsigned Digit(unsigned char byte) noexcept {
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
template <typename Result, typename Unsigned>
Result Parse(const char* text, char** end, int base) noexcept {
    static constexpr RadixLimits<Unsigned> limits{};
    constexpr Unsigned                     maximum      = static_cast<Unsigned>(-1);
    constexpr bool                         signedResult = Result(-1) < Result(0);
    constexpr Unsigned                     positive     = signedResult ? maximum >> 1 : maximum;

    if (base != 0 && (base < 2 || base > 36)) {
        errno = EINVAL;
        return 0;
    }

    const char* cursor = text;
    while (isspace(static_cast<unsigned char>(*cursor))) {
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

    const char*    first    = cursor;
    const auto     radix    = static_cast<unsigned>(base);
    const Unsigned limit    = positive + (negative && signedResult);
    const Unsigned cutoff   = limits.quotient[radix];
    Unsigned       value    = 0;
    bool           overflow = false;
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
        *end = const_cast<char*>(first == cursor ? text : cursor);
    }

    if (overflow) {
        errno = ERANGE;
        value = limit;
    }

    /*
     * Negate in unsigned arithmetic to represent the signed minimum safely.
     */
    if (negative && (signedResult || !overflow)) {
        value = Unsigned(0) - value;
    }

    return static_cast<Result>(value);
}

}  // namespace

/**
 * @brief Parses a long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" long strtol(const char* text, char** end, int base) noexcept {
    return Parse<long, unsigned long>(text, end, base);
}

/**
 * @brief Parses an unsigned long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" unsigned long strtoul(const char* text, char** end, int base) noexcept {
    return Parse<unsigned long, unsigned long>(text, end, base);
}

/**
 * @brief Parses a long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" long long strtoll(const char* text, char** end, int base) noexcept {
    return Parse<long long, unsigned long long>(text, end, base);
}

/**
 * @brief Parses an unsigned long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" unsigned long long strtoull(const char* text, char** end, int base) noexcept {
    return Parse<unsigned long long, unsigned long long>(text, end, base);
}

/**
 * @brief Converts a decimal prefix to int.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
extern "C" int atoi(const char* text) noexcept {
    return static_cast<int>(strtol(text, nullptr, 10));
}

/**
 * @brief Converts a decimal prefix to long.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
extern "C" long atol(const char* text) noexcept {
    return static_cast<long>(strtol(text, nullptr, 10));
}

/**
 * @brief Converts a decimal prefix to long long.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
extern "C" long long atoll(const char* text) noexcept {
    return static_cast<long long>(strtoll(text, nullptr, 10));
}
