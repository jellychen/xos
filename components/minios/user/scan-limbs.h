/**
 * @file scan-limbs.h
 * @brief Unsigned arithmetic for exact decimal-to-binary input conversion.
 */

#ifndef MINIOS_USER_SCAN_LIMBS_H
#define MINIOS_USER_SCAN_LIMBS_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Borrows an array of base-2^32 limbs with room for one rounding bit.
 * @details The reader bounds decimal digit counts and exponents before scaling.
 * Zero has no live limbs. Every other value has a nonzero top limb.
 */
struct ScanLimbs {
    /**
     * @brief Least significant limb first, independent of target byte order.
     */
    uint32_t* words_;

    /**
     * @brief Number of initialized limbs in the normalized value.
     */
    unsigned count_{};

    /**
     * @brief Multiplies by a small integer and adds the incoming low digit.
     * @param factor Positive radix or power of a radix.
     * @param carry Low addend, replaced by each product's carry.
     */
    void Multiply(uint32_t factor, uint32_t carry = 0) noexcept {
        for (unsigned i = 0; i < count_; ++i) {
            const uint64_t product = static_cast<uint64_t>(words_[i]) * factor + carry;
            words_[i]              = static_cast<uint32_t>(product);
            carry                  = static_cast<uint32_t>(product >> 32);
        }
        if (carry) {
            words_[count_++] = carry;
        }
    }

    /**
     * @brief Applies the odd part of a decimal scale in word-sized chunks.
     * @param exponent Number of powers of five, zero for hexadecimal input.
     */
    void Scale(unsigned exponent) noexcept {
        /*
         * Thirteen is the largest exponent for which 5^n fits in a word.
         */
        while (exponent >= 13) {
            Multiply(1220703125);
            exponent -= 13;
        }
        uint32_t factor = 1;
        while (exponent) {
            factor *= 5;
            --exponent;
        }
        if (factor > 1) {
            Multiply(factor);
        }
    }

    /**
     * @brief Computes the length of a positive integer in binary digits.
     * @return One-based position of the top set bit.
     */
    [[nodiscard]] int Bits() const noexcept {
        return static_cast<int>(count_) * 32 - __builtin_clz(words_[count_ - 1]);
    }

    /**
     * @brief Multiplies a nonzero value by a power of two.
     * @param bits Shift amount used to align two significands.
     */
    void Shift(unsigned bits) noexcept {
        const unsigned whole = bits / 32;
        if (whole) {
            for (unsigned i = count_; i; --i) {
                words_[i + whole - 1] = words_[i - 1];
            }
            for (unsigned i = 0; i < whole; ++i) {
                words_[i] = 0;
            }
            count_ += whole;
        }
        if (bits & 31) {
            Multiply(1U << (bits & 31));
        }
    }

    /**
     * @brief Compares normalized unsigned values from the highest limb.
     * @param other Right operand, borrowed without modification.
     * @return Negative, zero or positive according to numeric order.
     */
    [[nodiscard]] int Compare(const ScanLimbs& other) const noexcept {
        if (count_ != other.count_) {
            return count_ < other.count_ ? -1 : 1;
        }
        for (unsigned i = count_; i; --i) {
            if (words_[i - 1] != other.words_[i - 1]) {
                return words_[i - 1] < other.words_[i - 1] ? -1 : 1;
            }
        }
        return 0;
    }

    /**
     * @brief Removes one divisor and normalizes the remainder.
     * @param other Positive divisor no greater than the current value.
     */
    void Subtract(const ScanLimbs& other) noexcept {
        uint64_t borrow = 0;
        for (unsigned i = 0; i < count_; ++i) {
            const uint64_t subtrahend = borrow + (i < other.count_ ? other.words_[i] : 0);
            borrow                    = words_[i] < subtrahend;
            words_[i] -= static_cast<uint32_t>(subtrahend);
        }
        while (count_ && !words_[count_ - 1]) {
            --count_;
        }
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
