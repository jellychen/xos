/**
 * @file pp-integer.h
 * @brief Host-width integer values used by strict preprocessing expressions.
 */

#ifndef TSCC_PP_INTEGER_H
#define TSCC_PP_INTEGER_H

#include <cstdint>
#include <cstring>

namespace XOS::TSCC::PP {

/**
 * @brief Stores a 64-bit preprocessing integer and its signedness without signed arithmetic UB.
 */
struct PpInteger {
    /**
     * @brief Constructs an integer from its modulo-2^64 bit representation.
     * @param bits Value bits, including the two's-complement representation of negative values.
     * @param isUnsigned Whether usual arithmetic conversions treat this value as unsigned.
     */
    PpInteger(uint64_t bits = 0, bool isUnsigned = false) : bits_(bits), unsigned_(isUnsigned) {
    }

    /**
     * @brief Reads the signed two's-complement interpretation without an out-of-range cast.
     * @return Signed value with the same 64 representation bits.
     */
    int64_t SignedValue() const {
        int64_t value;
        std::memcpy(&value, &bits_, sizeof(value));
        return value;
    }

    /**
     * @brief Value representation, always manipulated with defined unsigned arithmetic.
     */
    uint64_t bits_;

    /**
     * @brief Whether this value has the preprocessing unsigned integer type.
     */
    bool unsigned_;
};

}  // namespace XOS::TSCC::PP

#endif
