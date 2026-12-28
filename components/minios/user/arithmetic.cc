/**
 * @file arithmetic.cc
 * @brief Native signed absolute value and quotient/remainder functions.
 */

#include "user/arithmetic.h"

#include "user/include/stdlib.h"

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
extern "C" int abs(int value) noexcept {
    return static_cast<int>(XOS::MiniOS::Detail::Magnitude<unsigned int>(value));
}

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
extern "C" div_t div(int numerator, int denominator) noexcept {
    return XOS::MiniOS::Detail::Divide<div_t, unsigned int>(numerator, denominator);
}

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
extern "C" long labs(long value) noexcept {
    return static_cast<long>(XOS::MiniOS::Detail::Magnitude<unsigned long>(value));
}

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
extern "C" ldiv_t ldiv(long numerator, long denominator) noexcept {
    return XOS::MiniOS::Detail::Divide<ldiv_t, unsigned long>(numerator, denominator);
}

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
extern "C" long long llabs(long long value) noexcept {
    return static_cast<long long>(XOS::MiniOS::Detail::Magnitude<unsigned long long>(value));
}

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
extern "C" lldiv_t lldiv(long long numerator, long long denominator) noexcept {
    return XOS::MiniOS::Detail::Divide<lldiv_t, unsigned long long>(numerator, denominator);
}
