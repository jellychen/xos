/**
 * @file arithmetic.h
 * @brief Shared signed integer operations without a compiler runtime dependency.
 */

#ifndef MINIOS_USER_ARITHMETIC_H
#define MINIOS_USER_ARITHMETIC_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Forms the magnitude in an unsigned type, including the signed minimum.
 * @param value Signed operand of the same width as Unsigned.
 * @return Nonnegative magnitude.
 */
template <typename Unsigned, typename Signed>
[[nodiscard]] constexpr Unsigned Magnitude(Signed value) noexcept {
    const auto bits = static_cast<Unsigned>(value);
    return value < 0 ? Unsigned(0) - bits : bits;
}

/**
 * @brief Computes a quotient rounded toward zero and the corresponding remainder.
 * @param numerator Signed dividend with a representable quotient.
 * @param denominator Nonzero signed divisor.
 * @return Pair of signed results in the caller's public record type.
 */
template <typename Pair, typename Unsigned, typename Signed>
[[nodiscard]] Pair Divide(Signed numerator, Signed denominator) noexcept {
#if !defined(__arm__) || defined(__ARM_FEATURE_IDIV)
    if constexpr (sizeof(Signed) <= sizeof(void*)) {
        return {numerator / denominator, numerator % denominator};
    }
#endif

    /*
     * On targets without native division, align the highest subtractable
     * multiple. This also bounds the shift count for the minimum dividend.
     */
    Unsigned remainder = Magnitude<Unsigned>(numerator);
    Unsigned divisor   = Magnitude<Unsigned>(denominator);
    Unsigned bit       = 1;
    Unsigned quotient  = 0;
    if (divisor == 0) {
        __builtin_trap();
    }
    while (divisor <= (remainder >> 1)) {
        divisor <<= 1;
        bit <<= 1;
    }

    /*
     * Each subtraction contributes exactly one quotient bit. Restore the
     * signs separately so that the remainder follows the dividend.
     */
    do {
        if (remainder >= divisor) {
            remainder -= divisor;
            quotient |= bit;
        }
        divisor >>= 1;
        bit >>= 1;
    } while (bit);

    if ((numerator < 0) != (denominator < 0)) {
        quotient = Unsigned(0) - quotient;
    }
    if (numerator < 0) {
        remainder = Unsigned(0) - remainder;
    }
    return {static_cast<Signed>(quotient), static_cast<Signed>(remainder)};
}

}  // namespace XOS::MiniOS::Detail

#endif
