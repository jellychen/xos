/**
 * @file uv-spline.h
 * @brief Represents a polynomial or rational trim in native surface coordinates.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_UV_SPLINE_H
#define TS_SOLID_CURVE_UV_SPLINE_H

#include "solid/nurbs/basis.h"

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Immutable planar spline with a bounded parameter interval and positive weights.
 */
class UVSpline {
public:

    /**
     * @brief Reports the maximum planar spline degree.
     * @return Degree bound shared with spatial curves.
     */
    [[nodiscard]] static constexpr unsigned MaxDegree() noexcept {
        return Basis::MaxDegree();
    }

    /**
     * @brief Builds a polynomial trim with degree inferred from the full knot vector.
     * @param knots Ordered full knots with repetitions.
     * @param points Cartesian UV poles.
     * @return Owned spline or no value for an invalid record.
     */
    [[nodiscard]] static std::optional<UVSpline> Create(
        std::span<const double>     knots,
        std::span<const glm::dvec2> points);

    /**
     * @brief Builds a rational trim with degree inferred from the full knot vector.
     * @param knots Ordered full knots with repetitions.
     * @param homogeneous Poles in the form (u*w, v*w, w).
     * @return Owned spline or no value for an invalid record.
     */
    [[nodiscard]] static std::optional<UVSpline> Rational(
        std::span<const double>     knots,
        std::span<const glm::dvec3> homogeneous);

    /**
     * @brief Borrows the validated polynomial space.
     * @return Degree, full knots and active interval.
     */
    [[nodiscard]] const Basis& Space() const noexcept {
        return basis_;
    }

    /**
     * @brief Borrows the original homogeneous controls.
     * @return Projective UV poles in increasing index order.
     */
    [[nodiscard]] std::span<const glm::dvec3> Controls() const noexcept {
        return controls_;
    }

    /**
     * @brief Evaluates without extrapolating outside the trim.
     * @param t Spatial edge parameter.
     * @param left Use the preceding span at a knot.
     * @return Surface parameters or no value if undefined.
     */
    [[nodiscard]] std::optional<glm::dvec2> Point(double t, bool left = false) const noexcept;

    /**
     * @brief Computes position and first derivative in a single basis evaluation.
     * @param t Spatial edge parameter.
     * @param left Select the preceding span at an interior knot.
     * @return Position and tangent, or no value if either is undefined.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec2, 2>> Jet(double t, bool left = false)
        const noexcept;

    /**
     * @brief Evaluates only requested rows of the local basis.
     * @param t Native parameter.
     * @param order Highest requested derivative from zero through four.
     * @param left Select the preceding polynomial at an interior knot.
     * @return Finite components, or no value on failure.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec2, 5>>
    Derivatives(double t, unsigned order, bool left = false) const noexcept;

private:

    friend class PlanarSheet;

    /**
     * @brief Takes ownership after validation.
     * @param basis Native parameter space.
     * @param controls Homogeneous UV coordinates.
     * @param rational Whether weights participate in evaluation.
     */
    UVSpline(Basis&& basis, std::vector<glm::dvec3>&& controls, bool rational) noexcept;

    /**
     * @brief Full knots and weighted UV poles.
     */
    Basis                   basis_;
    std::vector<glm::dvec3> controls_;
    bool                    rational_;

    /**
     * @brief Keep analytic evaluation for projected segments while exposing their spline poles.
     */
    bool analytic_line_ = false;
};

}

#endif
