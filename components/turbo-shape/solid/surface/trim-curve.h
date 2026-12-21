/**
 * @file trim-curve.h
 * @brief Holds a fitted UV curve in the parameter interval of a spatial edge.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_TRIM_CURVE_H
#define TS_SOLID_SURFACE_TRIM_CURVE_H

#include "solid/curve/uv-spline.h"

#include <optional>
#include <span>
#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Uniform cubic Bezier chain with shared endpoints and continuous first derivatives.
 * @details Evaluation retains unwrapped periodic coordinates. The sampled distances
 * describe a fit and do not certify an entire shell or provide an interval bound.
 */
class TrimCurve {
public:

    /**
     * @brief Returns the native spatial curve parameter interval.
     * @return Inclusive start and end.
     */
    [[nodiscard]] glm::dvec2 Range() const noexcept {
        return range_;
    }

    /**
     * @brief Borrows cubic poles in increasing edge order.
     * @return Three additional controls for each piece after the initial point.
     */
    [[nodiscard]] std::span<const glm::dvec2> Controls() const noexcept {
        return controls_;
    }

    /**
     * @brief Returns the largest sampled distance between the edge and the lifted fit.
     * @return Measured separation in model units.
     */
    [[nodiscard]] double SampledGap() const noexcept {
        return gap_;
    }

    /**
     * @brief Computes the record tolerance from the seventeen edge stations.
     * @param current Existing edge tolerance in millimeters.
     * @return Suggested record value or no value if the one millimeter limit is exceeded.
     */
    [[nodiscard]] std::optional<double> RecordTolerance(double current) const noexcept;

    /**
     * @brief Materializes the full cubic B-spline record only when requested.
     * @return Explicit knots and unit-weight poles or no value for an invalid chain.
     */
    [[nodiscard]] std::optional<UVSpline> ToSpline() const;

    /**
     * @brief Evaluates the UV curve in the original spatial parameter.
     * @param t Edge parameter.
     * @return Native coordinates or no value outside the interval.
     */
    [[nodiscard]] std::optional<glm::dvec2> Point(double t) const noexcept;

    /**
     * @brief Evaluates the UV derivative with respect to the spatial parameter.
     * @param t Edge parameter.
     * @return Parameter derivative or no value for invalid input or overflow.
     */
    [[nodiscard]] std::optional<glm::dvec2> Derivative(double t) const noexcept;

private:

    friend class SurfaceProjector;

    /**
     * @brief Allocates a complete chain before the first projection.
     * @param range Source curve limits.
     */
    explicit TrimCurve(glm::dvec2 range);

    /**
     * @brief Locates a span and evaluates a value or its derivative.
     * @param t Native parameter.
     * @param derivative True for the tangent.
     * @return Finite result or no value.
     */
    [[nodiscard]] std::optional<glm::dvec2> Evaluate(double t, bool derivative) const noexcept;

    /**
     * @brief Spatial parameter limits and UV poles followed by dense and record sample gaps.
     */
    glm::dvec2              range_;
    std::vector<glm::dvec2> controls_;
    double                  gap_        = 0.;
    double                  record_gap_ = 0.;
};

}

#endif
