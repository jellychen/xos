/**
 * @file range.h
 * @brief Range for geometry primitives.
 */

#ifndef TS_BASE_MATH_RANGE_H
#define TS_BASE_MATH_RANGE_H

#include "base/require.h"
#include "scalar.h"

namespace XOS::TS::Math {

/**
 * @brief Range for geometry.
 */
class Range {
public:

    /**
     * @brief Initializes the range from the supplied parameters.
     * @param a First operand.
     * @param b Second operand.
     */
    Range(Scalar a = 0, Scalar b = 0) {
        Set(a, b);
    }

    /**
     * @brief Named endpoints and indexed access to the same coordinate pair.
     */
    union {
        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief Component L.
             */
            Scalar l_;

            /**
             * @brief Component R.
             */
            Scalar r_;
        };

        /**
         * @brief Contiguous coordinate components.
         */
        Scalar v_[2];
    };

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Range& other) const {
        return XOS::TS::Base::Equal(l_, other.l_) && XOS::TS::Base::Equal(r_, other.r_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Range& other) const {
        return !operator==(other);
    }

    /**
     * @brief Checks whether the range contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return r_ > l_;
    }

    /**
     * @brief Stores the supplied range value.
     * @param a First operand.
     * @param b Second operand.
     */
    void Set(Scalar a, Scalar b) {
        l_ = std::min<Scalar>(a, b);
        r_ = std::max<Scalar>(a, b);
    }

    /**
     * @brief Retrieves the l of the range.
     * @return Computed scalar.
     */
    Scalar L() const {
        return l_;
    }

    /**
     * @brief Retrieves the r of the range.
     * @return Computed scalar.
     */
    Scalar R() const {
        return r_;
    }

    /**
     * @brief Measures the geometric length.
     * @return Length in model units.
     */
    Scalar Length() const {
        return r_ - l_;
    }

    /**
     * @brief Tests whether the range is in.
     * @param scalar Scalar.
     * @return True when the range is in.
     */
    bool IsIn(Scalar scalar) {
        return scalar <= r_ && scalar >= l_;
    }
};

}

#endif
