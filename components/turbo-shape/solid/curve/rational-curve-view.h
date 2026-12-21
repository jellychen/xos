/**
 * @file rational-curve-view.h
 * @brief Borrows a weighted control polygon and its full spline space.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RATIONAL_CURVE_VIEW_H
#define TS_SOLID_CURVE_RATIONAL_CURVE_VIEW_H

#include "curve.h"

namespace XOS::TS::Solid {

/**
 * @brief Non-owning curve data for boundary checks before constructing a persistent curve.
 */
struct RationalCurveView {
    /**
     * @brief Polynomial degree.
     */
    unsigned degree_;

    /**
     * @brief Full knot sequence including endpoint repetitions.
     */
    std::span<const double> knots_;

    /**
     * @brief Homogeneous controls in increasing parameter order.
     */
    std::span<const glm::dvec4> controls_;

    /**
     * @brief Borrows an existing spline for the lifetime of the query.
     * @param curve Persistent curve, which must outlive the view.
     */
    RationalCurveView(const Curve& curve) noexcept
        : degree_(curve.Space().Degree()),
          knots_(curve.Space().Knots()),
          controls_(curve.Controls()) {
    }

    /**
     * @brief Borrows raw spline data for validation during the query.
     * @param degree Polynomial degree.
     * @param knots Knot vector retained by the caller.
     * @param controls Weighted points retained by the caller.
     */
    RationalCurveView(
        unsigned                    degree,
        std::span<const double>     knots,
        std::span<const glm::dvec4> controls) noexcept
        : degree_(degree), knots_(knots), controls_(controls) {
    }

    /**
     * @brief Prevents views from retaining pointers into a temporary curve.
     * @param curve Temporary source.
     */
    RationalCurveView(Curve&& curve) = delete;
};

}

#endif
