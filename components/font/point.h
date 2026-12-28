/**
 * @file point.h
 * @brief Provides model-space arithmetic for font curves and offsets.
 */

#ifndef XOS_FONT_POINT_H
#define XOS_FONT_POINT_H

namespace XOS::Font {

/**
 * @brief A planar position or displacement measured in model units.
 */
struct Point {
    /**
     * @brief Horizontal coordinate increasing along the baseline.
     */
    double x_ = 0.0;

    /**
     * @brief Vertical coordinate increasing toward the ascenders.
     */
    double y_ = 0.0;
};

/**
 * @brief Translate a point by a displacement.
 * @param a Original point.
 * @param b Displacement.
 * @return Translated point.
 */
[[nodiscard]] constexpr Point operator+(Point a, Point b) noexcept {
    return {a.x_ + b.x_, a.y_ + b.y_};
}

/**
 * @brief Form a directed displacement.
 * @param a Destination.
 * @param b Origin.
 * @return Vector from the origin to the destination.
 */
[[nodiscard]] constexpr Point operator-(Point a, Point b) noexcept {
    return {a.x_ - b.x_, a.y_ - b.y_};
}

/**
 * @brief Scale both coordinates about the origin.
 * @param factor Signed multiplier.
 * @param point Position or displacement.
 * @return Scaled coordinates.
 */
[[nodiscard]] constexpr Point operator*(double factor, Point point) noexcept {
    return {factor * point.x_, factor * point.y_};
}

}

#endif
