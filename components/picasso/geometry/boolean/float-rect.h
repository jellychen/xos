/**
 * @file float-rect.h
 * @brief Single-precision bounds and rectangle intersection.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_RECT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_RECT_H

#include "float-point.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Axis-aligned bounds in the normalized input coordinate system.
 */
struct FloatRect {
    /**
     * @brief Maximum vertical coordinate in path units. Minimum horizontal coordinate in
     *     path units. Maximum horizontal coordinate in path units. Minimum vertical
     *     coordinate in path units.
     */
    float left_, top_, right_, bottom_;

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param p Position in path coordinates.
     */
    void SetBounds(std::span<const FloatPoint> p) {
        *this = Bounds(p);
    }

    /**
     * @brief Replace all four sides in path coordinates.
     * @param l Minimum x.
     * @param t Minimum y.
     * @param r Maximum x.
     * @param b Maximum y.
     */
    void SetLTRB(float l, float t, float r, float b) {
        *this = {l, t, r, b};
    }

    /**
     * @brief Enumerate corners clockwise from the top left in screen coordinates.
     * @return Rectangle corners in clockwise order.
     */
    std::array<FloatPoint, 4> ToQuad() const {
        return {
            {{left_, top_}, {right_, top_}, {right_, bottom_}, {left_, bottom_}}
        };
    }

    /**
     * @brief Read the minimum horizontal coordinate.
     * @return Minimum horizontal coordinate.
     */
    float Left() const {
        return left_;
    }

    /**
     * @brief Read the minimum vertical coordinate.
     * @return Minimum vertical coordinate.
     */
    float Top() const {
        return top_;
    }

    /**
     * @brief Read the maximum horizontal coordinate.
     * @return Maximum horizontal coordinate.
     */
    float Right() const {
        return right_;
    }

    /**
     * @brief Read the maximum vertical coordinate.
     * @return Maximum vertical coordinate.
     */
    float Bottom() const {
        return bottom_;
    }

    /**
     * @brief Measure horizontal extent in path units.
     * @return Signed horizontal extent in path units.
     */
    float Width() const {
        return right_ - left_;
    }

    /**
     * @brief Measure vertical extent in path units.
     * @return Signed vertical extent in path units.
     */
    float Height() const {
        return bottom_ - top_;
    }

    /**
     * @brief Test whether the geometry is empty.
     * @return True when the geometry is empty.
     */
    bool IsEmpty() const {
        return !(left_ < right_ && top_ < bottom_);
    }

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param b Bounds of the other region.
     * @return True when the operands have a common region.
     */
    bool Intersect(FloatRect b) {
        left_   = std::max(left_, b.left_);
        top_    = std::max(top_, b.top_);
        right_  = std::min(right_, b.right_);
        bottom_ = std::min(bottom_, b.bottom_);
        return !IsEmpty();
    }

    /**
     * @brief Enlarge the active enclosure to include the second range.
     * @param b Bounds of the other region.
     */
    void Join(FloatRect b) {
        if (b.IsEmpty()) {
            return;
        }
        if (IsEmpty()) {
            *this = b;
            return;
        }
        left_   = std::min(left_, b.left_);
        top_    = std::min(top_, b.top_);
        right_  = std::max(right_, b.right_);
        bottom_ = std::max(bottom_, b.bottom_);
    }

    /**
     * @brief Read the axis-aligned enclosure in path units.
     * @param pts Control points in path order.
     * @return Axis-aligned enclosure in path units.
     */
    static FloatRect Bounds(std::span<const FloatPoint> pts) {
        FloatRect b{};
        if (!pts.empty()) {
            b = {pts[0].x_, pts[0].y_, pts[0].x_, pts[0].y_};
            for (auto p : pts) {
                b.left_   = std::min(b.left_, p.x_);
                b.right_  = std::max(b.right_, p.x_);
                b.top_    = std::min(b.top_, p.y_);
                b.bottom_ = std::max(b.bottom_, p.y_);
            }
        }
        return b;
    }
};

}

#endif
