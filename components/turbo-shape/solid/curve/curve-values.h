/**
 * @file curve-values.h
 * @brief Evaluates the active spatial or planar control polygon in SMLib order.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CURVE_VALUES_H
#define TS_SOLID_CURVE_CURVE_VALUES_H

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Projects a homogeneous spline value and checks all Cartesian components.
 * @param h Homogeneous sum.
 * @param rational Divide by the last component on rational curves.
 * @return Finite Cartesian position, if defined.
 */
template <class Point, class Pole>
std::optional<Point> ProjectCurve(const Pole& h, bool rational) noexcept {
    const double weight = h[Point::length()];
    if (rational && !CanDivide(weight)) {
        return {};
    }
    const Point p = rational ? Point(h) / weight : Point(h);
    for (int j = 0; j < Point::length(); ++j) {
        if (!std::isfinite(p[j])) {
            return {};
        }
    }
    return p;
}

/**
 * @brief Accumulates weighted coordinates with the sm_BasisEval and sm_CrvEval order.
 * @param basis Curve parameter space.
 * @param poles Homogeneous polygon.
 * @param t Native parameter.
 * @param left Select the preceding span at a break.
 * @param rational Whether to divide the homogeneous position by its weight.
 * @return Cartesian point or an empty result at a pole.
 */
template <class Point, class Polygon>
std::optional<Point>
CurvePoint(const Basis& basis, const Polygon& poles, double t, bool left, bool rational) noexcept {
    if (!std::isfinite(t)) {
        return {};
    }
    const auto range = basis.Range();
    if (basis.IsClamped() && (t == range.x || t == range.y)) {
        return ProjectCurve<Point>(t == range.x ? poles.front() : poles.back(), rational);
    }
    const auto             span = basis.Span(t, left);
    std::array<double, 17> row;
    if (!CurveWeights(basis, span, t, row)) {
        return {};
    }
    typename Polygon::value_type h(0.);
    for (unsigned i = 0; i <= basis.Degree(); ++i) {
        const auto& pole = poles[span - basis.Degree() + i];
        if (row[i] == 1.) {
            h += pole;
        } else if (row[i] != 0.) {
            h += row[i] * pole;
        }
    }
    return ProjectCurve<Point>(h, rational);
}

/**
 * @brief Reduces weighted basis rows in ascending pole order.
 * @param rows Active basis coefficients by derivative order.
 * @param controls First control point in the span.
 * @param degree Polynomial degree.
 * @param rational Whether to remove weights through the denominator recurrence.
 * @return Finite Cartesian derivative rows.
 */
template <unsigned Order, class Point, class Pole, class Rows>
std::optional<std::array<Point, 5>>
ReduceCurve(const Rows& rows, const Pole* controls, unsigned degree, bool rational) noexcept {
    std::array<Point, 5>  result{};
    constexpr int         kWeight = Point::length();
    std::array<double, 5> d{};
    if (rational) {
        for (unsigned k = 0; k <= Order; ++k) {
            for (unsigned i = 0; i <= degree; ++i) {
                d[k] += controls[i][kWeight] * rows[k][i];
            }
        }
        if (!CanDivide(d[0])) {
            return {};
        }
    }
    for (unsigned i = 0; i <= degree; ++i) {
        const auto& h = controls[i];
        if (!rational) {
            for (unsigned k = 0; k <= Order; ++k) {
                result[k] += rows[k][i] * Point(h);
            }
            continue;
        }
        const double w = h[kWeight];
        if (w == 0.) {
            return {};
        }
        const Point           pole = Point(h) * (1. / w);
        std::array<double, 5> derivatives;
        for (unsigned k = 0; k <= Order; ++k) {
            double value = w * rows[k][i];
            for (unsigned j = 1; j <= k; ++j) {
                value -= kBinomial[k][j] * d[j] * derivatives[k - j];
            }
            derivatives[k] = value / d[0];
            result[k] += derivatives[k] * pole;
        }
    }
    for (unsigned k = 0; k <= Order; ++k) {
        for (int axis = 0; axis < kWeight; ++axis) {
            if (!std::isfinite(result[k][axis])) {
                return {};
            }
        }
    }
    return result;
}

/**
 * @brief Forms rational basis derivatives before accumulating Cartesian control points.
 * @param basis Native parameter space.
 * @param poles Original homogeneous polygon.
 * @param t Native parameter.
 * @param order Highest derivative requested.
 * @param left Select the preceding span at a break.
 * @param rational Apply the denominator derivative recurrence for weighted poles.
 * @return Position and derivative rows or failure on singular data.
 */
template <class Point, class Pole>
std::optional<std::array<Point, 5>> CurveDerivatives(
    const Basis&             basis,
    const std::vector<Pole>& poles,
    double                   t,
    unsigned                 order,
    bool                     left,
    bool                     rational) noexcept {
    if (!order) {
        std::array<Point, 5> result{};
        const auto           point = CurvePoint<Point>(basis, poles, t, left, rational);
        if (!point) {
            return {};
        }
        result[0] = *point;
        return result;
    }
    if (order <= 2) {
        if (!std::isfinite(t)) {
            return {};
        }
        const auto                            span     = basis.Span(t, left);
        const auto*                           controls = poles.data() + span - basis.Degree();
        std::array<std::array<double, 17>, 3> rows;
        if (order == 1) {
            if (!FillShortRows<true, false>(basis, span, t, rows)) {
                return {};
            }
            return ReduceCurve<1, Point>(rows, controls, basis.Degree(), rational);
        }
        if (!FillShortRows<true, true>(basis, span, t, rows)) {
            return {};
        }
        return ReduceCurve<2, Point>(rows, controls, basis.Degree(), rational);
    }
    const auto values = basis.Evaluate(t, order, left);
    if (!values) {
        return {};
    }
    const auto* controls = poles.data() + values->first_;
    return order == 3 ? ReduceCurve<3, Point>(values->rows_, controls, basis.Degree(), rational)
                      : ReduceCurve<4, Point>(values->rows_, controls, basis.Degree(), rational);
}
}

#endif
