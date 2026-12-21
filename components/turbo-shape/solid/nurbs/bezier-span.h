/**
 * @file bezier-span.h
 * @brief Extracts a local Bezier control polygon without constructing a curve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BEZIER_SPAN_H
#define TS_SOLID_NURBS_BEZIER_SPAN_H

#include "basis.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Blends one control pair during Bezier extraction.
 * @param left Lower-index control.
 * @param right Higher-index control replaced by the result.
 * @param low Start of the support.
 * @param t Knot to insert.
 * @param high End of the support.
 * @return True if the normalized knot lies in the unit interval.
 */
template <class Point>
bool BlendSpanPair(const Point& left, Point& right, double low, double t, double high) noexcept {
    const auto u = (t - low) / (high - low);
    if (!(u >= 0. && u <= 1.)) {
        return false;
    }
    right = (1. - u) * left + u * right;
    return true;
}

/**
 * @brief Inserts both limits into one active span using two triangular de Boor recurrences.
 * @param k Increasing knot sequence including the local support.
 * @param d Degree of the active polygon.
 * @param i Index of the nonempty span containing the interval.
 * @param a Lower limit.
 * @param b Upper limit.
 * @param net Active controls in increasing order, replaced with the restricted Bezier polygon.
 * @param blend Control interpolation or its outward-rounded enclosure.
 * @return False on an invalid interval or unsupported knot spacing.
 */
template <class Point, std::size_t N, class Blend = decltype(&BlendSpanPair<Point>)>
[[nodiscard]] bool BezierSpan(
    std::span<const double> k,
    unsigned                d,
    std::size_t             i,
    double                  a,
    double                  b,
    std::array<Point, N>&   net,
    Blend                   blend = &BlendSpanPair<Point>) noexcept {
    if (!d || d >= N || i < d || i >= k.size() || k.size() - i <= d + 1 ||
        !(k[i] <= a && a < b && b <= k[i + 1])) {
        return false;
    }
    if (k[i - d + 1] != a) {
        std::array<Point, N> row;
        for (unsigned j = 0; j <= d; ++j) {
            row[j] = net[j];
        }
        for (unsigned r = 1; r <= d; ++r) {
            for (unsigned j = d; j >= r; --j) {
                const auto lo = k[i - d + j], hi = k[i + 1 + j - r];
                if (!blend(row[j - 1], row[j], lo, a, hi)) {
                    return false;
                }
            }
            net[d - r] = row[d];
        }
    }
    if (k[i + d] != b) {
        for (unsigned r = 1; r <= d; ++r) {
            for (unsigned j = d; j >= r; --j) {
                if (!blend(net[j - 1], net[j], a, b, k[i + j - r + 1])) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Restricts a validated spline span to a Bezier polygon.
 * @param basis Knot direction shared by all control points.
 * @param i Index of the nonempty span containing the interval.
 * @param a Lower limit.
 * @param b Upper limit.
 * @param net Active controls in increasing order, replaced with the restricted Bezier polygon.
 * @return False on an invalid interval or unsupported knot spacing.
 */
template <class Point, std::size_t N>
[[nodiscard]] bool BezierSpan(
    const Basis&          basis,
    std::size_t           i,
    double                a,
    double                b,
    std::array<Point, N>& net) noexcept {
    return BezierSpan(basis.Knots(), basis.Degree(), i, a, b, net);
}

}

#endif
