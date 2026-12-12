/**
 * @file float-point.h
 * @brief Binary32 coordinates shared at graph junctions.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_POINT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_POINT_H

#include "scalar.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Binary32 path coordinate or displacement before intersection solving.
 */
struct FloatPoint {
    /**
     * @brief Horizontal coordinate in path units. Vertical coordinate in path units.
     */
    float x_, y_;

    /**
     * @brief Construct a value from the supplied components.
     * @param x Horizontal coordinate or scalar component.
     * @param y Vertical coordinate or scalar component.
     * @return Position in path coordinates.
     */
    static FloatPoint Make(float x, float y) {
        return {x, y};
    }

    /**
     * @brief Read the horizontal component in path units.
     * @return Horizontal position in path units.
     */
    float X() const {
        return x_;
    }

    /**
     * @brief Read the vertical component in path units.
     * @return Vertical position in path units.
     */
    float Y() const {
        return y_;
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param i Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    float operator[](size_t i) const {
        return i ? y_ : x_;
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param x Horizontal coordinate or scalar component.
     * @param y Vertical coordinate or scalar component.
     */
    void Set(float x, float y) {
        *this = {x, y};
    }

    /**
     * @brief Reject infinite coordinates and unordered floating-point values.
     * @return True when all tested values are finite.
     */
    bool IsFinite() const {
        return Boolean::IsFinite(x_, y_);
    }

    /**
     * @brief Compare corresponding components for exact equality.
     * @param other Other value in this component-wise operation.
     * @return True when all components agree.
     */
    bool operator==(const FloatPoint& other) const = default;

    /**
     * @brief Add corresponding components.
     * @param p Right operand.
     * @return Result of the component-wise operation.
     */
    FloatPoint operator+(FloatPoint p) const {
        return {x_ + p.x_, y_ + p.y_};
    }

    /**
     * @brief Compute the directed component difference.
     * @param p Right operand.
     * @return Result of the component-wise operation.
     */
    FloatPoint operator-(FloatPoint p) const {
        return {x_ - p.x_, y_ - p.y_};
    }

    /**
     * @brief Reverse the direction of each component.
     * @return Result of the component-wise operation.
     */
    FloatPoint operator-() const {
        return {-x_, -y_};
    }

    /**
     * @brief Multiply the components by the supplied factor.
     * @param p Right operand.
     * @return Result of the component-wise operation.
     */
    FloatPoint operator*(FloatPoint p) const {
        return {x_ * p.x_, y_ * p.y_};
    }

    /**
     * @brief Multiply the components by the supplied factor.
     * @param t Right operand.
     * @return Result of the component-wise operation.
     */
    FloatPoint operator*(float t) const {
        return {x_ * t, y_ * t};
    }

    /**
     * @brief Multiply the components by the supplied factor.
     * @param t Right operand.
     * @param p Right operand.
     * @return Result of the component-wise operation.
     */
    friend FloatPoint operator*(float t, FloatPoint p) {
        return p * t;
    }

    /**
     * @brief Accumulate the displacement in place.
     * @param p Right operand.
     * @return Reference to the updated value.
     */
    FloatPoint& operator+=(FloatPoint p) {
        return *this = *this + p;
    }

    /**
     * @brief Subtract the displacement in place.
     * @param p Right operand.
     * @return Reference to the updated value.
     */
    FloatPoint& operator-=(FloatPoint p) {
        return *this = *this - p;
    }

    /**
     * @brief Compute the signed area of the parallelogram spanned by two directions.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return Signed product in squared path units.
     */
    static float CrossProduct(FloatPoint a, FloatPoint b) {
        return a.x_ * b.y_ - a.y_ * b.x_;
    }

    /**
     * @brief Project one displacement onto another without normalizing.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return Signed product in squared path units.
     */
    static float DotProduct(FloatPoint a, FloatPoint b) {
        return a.x_ * b.x_ + a.y_ * b.y_;
    }

    /**
     * @brief Evaluate the scalar product of two displacements.
     * @param b Position in path coordinates.
     * @return Signed product in squared path units.
     */
    float Dot(FloatPoint b) const {
        return DotProduct(*this, b);
    }

    /**
     * @brief Determine relative orientation by the signed cross product.
     * @param b Position in path coordinates.
     * @return Signed product in squared path units.
     */
    float Cross(FloatPoint b) const {
        return CrossProduct(*this, b);
    }

    /**
     * @brief Read the Euclidean norm in path units.
     * @return Euclidean norm in path units.
     */
    float Length() const {
        return std::sqrt(Dot(*this));
    }

    /**
     * @brief Read the Euclidean separation in path units.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return Euclidean separation in path units.
     */
    static float Distance(FloatPoint a, FloatPoint b) {
        return (a - b).Length();
    }
};

using FloatVector = FloatPoint;

namespace FloatPointPriv {

/**
 * @brief Read the squared separation in path units.
 * @param a Position in path coordinates.
 * @param b Position in path coordinates.
 * @return Squared separation in path units.
 */
inline float DistanceToSqd(FloatPoint a, FloatPoint b) {
    auto v = a - b;
    return v.Dot(v);
}

/**
 * @brief Measure squared distance to a projection on the closed chord.
 * @param p Position in path coordinates.
 * @param a Position in path coordinates.
 * @param b Position in path coordinates.
 * @return Squared separation to the nearest point of the segment.
 */
inline float DistanceToLineSegmentBetweenSqd(FloatPoint p, FloatPoint a, FloatPoint b) {
    auto  u = b - a, v = p - a;
    float d = u.Dot(v), l = u.Dot(u);
    if (d <= 0) {
        return v.Dot(v);
    }
    if (d > l) {
        return DistanceToSqd(b, p);
    }
    float c = u.Cross(v), r = c / l * c;
    return std::isfinite(r) ? r : v.Dot(v);
}
}

}

#endif
