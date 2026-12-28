/**
 * @file inttypes.cc
 * @brief Maximum-width signed arithmetic and byte or wide string conversions.
 */

#include "user/include/inttypes.h"

#include "user/arithmetic.h"
#include "user/integer-parse.h"

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
extern "C" intmax_t imaxabs(intmax_t value) noexcept {
    return static_cast<intmax_t>(XOS::MiniOS::Detail::Magnitude<uintmax_t>(value));
}

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
extern "C" imaxdiv_t imaxdiv(intmax_t numerator, intmax_t denominator) noexcept {
    return XOS::MiniOS::Detail::Divide<imaxdiv_t, uintmax_t>(numerator, denominator);
}

/**
 * @brief Parses a maximum-width integer in a byte string.
 * @param text Input with optional leading space and sign.
 * @param end Optional output position, set to text when no digits match.
 * @param base Radix from 2 through 36, or zero for automatic detection.
 * @return Converted value, zero with EINVAL for a bad base, or a bound with ERANGE.
 */
extern "C" intmax_t strtoimax(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<intmax_t, uintmax_t>(text, end, base);
}

/**
 * @brief Parses a maximum-width integer in a byte string.
 * @param text Input with optional leading space and sign.
 * @param end Optional output position, set to text when no digits match.
 * @param base Radix from 2 through 36, or zero for automatic detection.
 * @return Converted value, zero with EINVAL for a bad base, or a bound with ERANGE.
 */
extern "C" uintmax_t strtoumax(const char* text, char** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<uintmax_t, uintmax_t>(text, end, base);
}

/**
 * @brief Parses a maximum-width integer in a wide string.
 * @param text Input with optional leading space and sign.
 * @param end Optional output position, set to text when no digits match.
 * @param base Radix from 2 through 36, or zero for automatic detection.
 * @return Converted value, zero with EINVAL for a bad base, or a bound with ERANGE.
 */
extern "C" intmax_t wcstoimax(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<intmax_t, uintmax_t>(text, end, base);
}

/**
 * @brief Parses a maximum-width integer in a wide string.
 * @param text Input with optional leading space and sign.
 * @param end Optional output position, set to text when no digits match.
 * @param base Radix from 2 through 36, or zero for automatic detection.
 * @return Converted value, zero with EINVAL for a bad base, or a bound with ERANGE.
 */
extern "C" uintmax_t wcstoumax(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<uintmax_t, uintmax_t>(text, end, base);
}
