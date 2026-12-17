/**
 * @file location.h
 * @brief Location for geometry primitives.
 */

#ifndef TS_BASE_MATH_LOCATION_H
#define TS_BASE_MATH_LOCATION_H

#include "base/require.h"
#include "scalar.h"

namespace XOS::TS::Math {

/**
 * @brief Location for geometry.
 */
class Location {
public:

    /**
     * @brief Named coordinates and indexed access to the same location.
     */
    union {
        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief X coordinate.
             */
            Scalar x_;

            /**
             * @brief Y coordinate.
             */
            Scalar y_;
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
    bool operator==(const Location& other) const {
        return XOS::TS::Base::Equal(x_, other.x_) && XOS::TS::Base::Equal(y_, other.y_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Location& other) const {
        return !operator==(other);
    }

    /**
     * @brief Returns the current displacement.
     * @param x X component.
     * @param y Y component.
     * @return Offset.
     */
    Location Offset(Scalar x, Scalar y) const {
        return {x_ + x, y_ + y};
    }
};

}

#endif
