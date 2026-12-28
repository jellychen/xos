/**
 * @file integer.cc
 * @brief Integer conversion for the native ILP32 and LP64 user libraries.
 */

#include "user/include/stdlib.h"

#include "user/integer-parse.h"

/**
 * @brief Parses a long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" long strtol(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<long, unsigned long>(text, end, base);
}

/**
 * @brief Parses an unsigned long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" unsigned long strtoul(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<unsigned long, unsigned long>(text, end, base);
}

/**
 * @brief Parses a long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" long long strtoll(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<long long, unsigned long long>(text, end, base);
}

/**
 * @brief Parses an unsigned long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
extern "C" unsigned long long strtoull(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<unsigned long long, unsigned long long>(
        text, end, base);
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
