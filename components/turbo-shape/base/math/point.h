/**
 * @file point.h
 * @brief Point for geometry primitives.
 */

#ifndef TS_BASE_MATH_POINT_H
#define TS_BASE_MATH_POINT_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Represents a point in model coordinates.
 */
class Point {
public:

    /**
     * @brief Named coordinates and contiguous components of the same point.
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

        /**
         * @brief Vector view of the coordinate storage.
         */
        glm::vec2 vec_;
    };

    /**
     * @brief Resets all components to zero.
     */
    void SetZero() {
        x_ = 0;
        y_ = 0;
    }

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Point& other) const {
        return XOS::TS::Base::Equal(x_, other.x_) && XOS::TS::Base::Equal(y_, other.y_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Point& other) const {
        return !operator==(other);
    }
};

}

#endif
