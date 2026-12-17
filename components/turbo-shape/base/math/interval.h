/**
 * @file interval.h
 * @brief Interval for geometry primitives.
 */

#ifndef TS_BASE_MATH_INTERVAL_H
#define TS_BASE_MATH_INTERVAL_H

#include "base/require.h"
#include "scalar.h"

namespace XOS::TS::Math {

/**
 * @brief Interval for geometry.
 */
class Interval {
public:

    /**
     * @brief Named bounds and their contiguous coordinate representation.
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
             * @brief Component T.
             */
            Scalar t_;

            /**
             * @brief Component R.
             */
            Scalar r_;

            /**
             * @brief Second component.
             */
            Scalar b_;
        };

        /**
         * @brief Contiguous coordinate components.
         */
        Scalar v_[4];
    };

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Interval& other) const {
        return XOS::TS::Base::Equal(l_, other.l_) && XOS::TS::Base::Equal(t_, other.t_) &&
               XOS::TS::Base::Equal(r_, other.r_) && XOS::TS::Base::Equal(b_, other.b_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Interval& other) const {
        return !operator==(other);
    }
};

}

#endif
