/**
 * @file point.h
 * @brief Point for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_POINT_H
#define TS_BASE_MATH_SPATIAL_POINT_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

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
            Math::Scalar x_;

            /**
             * @brief Y coordinate.
             */
            Math::Scalar y_;

            /**
             * @brief Z coordinate.
             */
            Math::Scalar z_;
        };

        /**
         * @brief Contiguous coordinate components.
         */
        Math::Scalar v_[3];

        /**
         * @brief Vector view of the coordinate storage.
         */
        glm::vec3 vec_;
    };

    /**
     * @brief Resets all components to zero.
     */
    void SetZero() {
        x_ = 0;
        y_ = 0;
        z_ = 0;
    }

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Point& other) const {
        return XOS::TS::Base::Equal(x_, other.x_) && XOS::TS::Base::Equal(y_, other.y_) &&
               XOS::TS::Base::Equal(z_, other.z_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Point& other) const {
        return !operator==(other);
    }

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix) {
        glm::vec4 p = glm::vec4(vec_, 1.0);
        p           = matrix * p;
        x_          = p.x / p.w;
        y_          = p.y / p.w;
        z_          = p.z / p.w;
    }
};

}

#endif
