/**
 * @file rect.h
 * @brief Rect for geometry primitives.
 */

#ifndef TS_BASE_MATH_RECT_H
#define TS_BASE_MATH_RECT_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Rect for geometry.
 */
class Rect {
public:

    /**
     * @brief Named rectangle coordinates and their contiguous storage.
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

            /**
             * @brief Homogeneous weight or fourth component.
             */
            Scalar w_;

            /**
             * @brief Component H.
             */
            Scalar h_;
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
    bool operator==(const Rect& other) const {
        return XOS::TS::Base::Equal(x_, other.x_) && XOS::TS::Base::Equal(y_, other.y_) &&
               XOS::TS::Base::Equal(w_, other.w_) && XOS::TS::Base::Equal(h_, other.h_);
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Rect& other) const {
        return !operator==(other);
    }

    /**
     * @brief Retrieves the min x of the rect.
     * @return Min x.
     */
    Scalar MinX() const {
        return x_;
    }

    /**
     * @brief Retrieves the min y of the rect.
     * @return Min y.
     */
    Scalar MinY() const {
        return y_;
    }

    /**
     * @brief Retrieves the max x of the rect.
     * @return Max x.
     */
    Scalar MaxX() const {
        return x_ + w_;
    }

    /**
     * @brief Retrieves the max y of the rect.
     * @return Max y.
     */
    Scalar MaxY() const {
        return y_ + h_;
    }

    /**
     * @brief Checks for area.
     * @return True if area is available.
     */
    bool HasArea() const {
        return !XOS::TS::Base::IsZero(w_) && w_ > 0 && !XOS::TS::Base::IsZero(h_) && h_ > 0;
    }

    /**
     * @brief Tests whether the rect is point in.
     * @param x X component.
     * @param y Y component.
     * @return True when the rect is point in.
     */
    bool IsPointIn(float x, float y) const {
        return x >= x_ && x <= x_ + w_ && y >= y_ && y <= y_ + h_;
    }

    /**
     * @brief Tests whether the rect is point in.
     * @param point Point in model coordinates.
     * @return True when the rect is point in.
     */
    bool IsPointIn(const glm::vec2& point) const {
        return IsPointIn(point.x, point.y);
    }

    /**
     * @brief Combines the selected elements into one result.
     * @param rect Rect.
     */
    void Merge(const Rect& rect);

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param rect Rect.
     */
    void Intersect(const Rect& rect);

    /**
     * @brief Tests the two geometric ranges for overlap.
     * @param rect Rect.
     * @return True if the requested operation succeeds.
     */
    bool Overlap(const Rect& rect) const;
};

}

#endif
