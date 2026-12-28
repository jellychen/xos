/**
 * @file scan-binary.h
 * @brief Rounds exact input ratios directly to the destination floating-point layout.
 */

#ifndef MINIOS_USER_SCAN_BINARY_H
#define MINIOS_USER_SCAN_BINARY_H

#include "user/include/errno.h"
#include "user/scan-limbs.h"

#include <stdarg.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Builds one signed binary32, binary64, extended or binary128 representation.
 * @details No floating-point register, division helper or intermediate double is required.
 */
struct ScanBinary {
    /**
     * @brief Binary digits including the implicit or explicit leading one.
     */
    int precision_;

    /**
     * @brief Exponent field bias and largest finite unbiased exponent.
     */
    int bias_;

    /**
     * @brief Low word first, with the sign applied only when storing the result.
     */
    uint32_t bits_[4]{};

    /**
     * @brief True for a leading minus sign, including negative zero.
     */
    bool negative_{};

    /**
     * @brief Sets a single bit in the significand.
     * @param position Zero-based position from the least significant bit.
     */
    void Set(int position) noexcept {
        bits_[position / 32] |= 1U << (position % 32);
    }

    /**
     * @brief Tests one significand or carry bit.
     * @param position Zero-based position from the least significant bit.
     * @return True if the given bit is set.
     */
    [[nodiscard]] bool Has(int position) const noexcept {
        return (bits_[position / 32] & (1U << (position % 32))) != 0;
    }

    /**
     * @brief Encodes the exponent after carrying out significand rounding.
     * @param exponent Biased exponent, including zero and the special all-ones field.
     */
    void Exponent(int exponent) noexcept {
        /*
         * Extended precision on x86 stores the integer bit separately.
         * Every other supported layout replaces it with the exponent field.
         */
        const int shift = precision_ == 64 ? 64 : precision_ - 1;
        bits_[shift / 32] &= (1U << (shift % 32)) - 1U;
        bits_[shift / 32] |= static_cast<uint32_t>(exponent) << (shift % 32);
    }

    /**
     * @brief Encodes an infinity or quiet NaN, clearing any prior carry.
     * @param nan True for a quiet NaN with an unspecified payload.
     */
    void Special(bool nan) noexcept {
        for (auto& word : bits_) {
            word = 0;
        }
        if (precision_ == 64) {
            Set(63);
        }
        if (nan) {
            Set(precision_ - 2);
        }
        Exponent(2 * bias_ + 1);
    }

    /**
     * @brief Rounds an out-of-range magnitude to signed zero or infinity.
     * @param high True on overflow and false on underflow.
     */
    void Range(bool high) noexcept {
        if (high) {
            Special(false);
        }
        errno = ERANGE;
    }

    /**
     * @brief Emits a correctly rounded binary significand using integer remainders.
     * @param top Positive numerator, consumed during bit extraction.
     * @param bottom Positive denominator, aligned in place.
     * @param scale Pending power of two.
     * @param sticky True if discarded digits contain a nonzero tail.
     */
    void Round(ScanLimbs& top, ScanLimbs& bottom, int scale, bool sticky) noexcept {
        int shift = top.Bits() - bottom.Bits();
        if (shift > 0) {
            bottom.Shift(shift);
        } else {
            top.Shift(-shift);
        }
        if (top.Compare(bottom) < 0) {
            top.Multiply(2);
            --shift;
        }

        /*
         * Align the quotient in [1,2). Subnormals start at a lower bit.
         * Exactly half of the minimum subnormal rounds to even zero.
         */
        int       exponent = scale + shift;
        const int minimum  = 1 - bias_;
        if (exponent > bias_ || exponent < minimum - precision_) {
            Range(exponent > bias_);
            return;
        }
        int bit = precision_ - 1;
        if (exponent < minimum) {
            bit -= minimum - exponent;
        }
        if (bit < 0) {
            if (top.Compare(bottom) > 0 || sticky) {
                Set(0);
            }
            errno = ERANGE;
            return;
        }

        /*
         * Keep twice the final remainder for a single nearest-even decision.
         * The sticky tail distinguishes an exact midpoint from a larger input.
         */
        for (; bit >= 0; --bit) {
            if (top.Compare(bottom) >= 0) {
                Set(bit);
                top.Subtract(bottom);
            }
            if (!top.count_) {
                break;
            }
            top.Multiply(2);
        }
        const int comparison = top.Compare(bottom);
        if (comparison > 0 || (comparison == 0 && (Has(0) || sticky))) {
            for (auto& word : bits_) {
                if (++word) {
                    break;
                }
            }
        }
        if (Has(precision_)) {
            bits_[precision_ / 32] = 0;
            Set(precision_ - 1);
            if (++exponent > bias_) {
                Range(true);
                return;
            }
        }
        if (exponent < minimum) {
            if (top.count_ || sticky) {
                errno = ERANGE;
            }
            Exponent(Has(precision_ - 1) ? 1 : 0);
        } else {
            Exponent(exponent + bias_);
        }
    }

    /**
     * @brief Publishes the native object representation with deterministic padding.
     * @param length Parsed destination modifier, l for double or L for long double.
     * @param arguments Next typed pointer supplied by the caller.
     */
    void Store(char length, va_list& arguments) noexcept {
        void*    destination;
        unsigned bytes;
        if (length == 'L') {
            destination = va_arg(arguments, long double*);
            bytes       = sizeof(long double);
        } else if (length == 'l') {
            destination = va_arg(arguments, double*);
            bytes       = sizeof(double);
        } else {
            destination = va_arg(arguments, float*);
            bytes       = sizeof(float);
        }
        if (negative_) {
            Set(precision_ == 64 ? 79 : static_cast<int>(bytes * 8 - 1));
        }
        auto* output = static_cast<unsigned char*>(destination);
        for (unsigned i = 0; i < bytes; ++i) {
            const unsigned offset = __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? bytes - 1 - i : i;
            output[offset]        = static_cast<unsigned char>(bits_[i / 4] >> (8 * (i % 4)));
        }
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
