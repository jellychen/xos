/**
 * @file curve.h
 * @brief Owns a rational B-spline profile and provides exact parameter edits.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CURVE_H
#define TS_SOLID_CURVE_CURVE_H

#include "solid/nurbs/basis.h"

#include <functional>
#include <utility>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Unchecked spline data for inspecting the result of a numerical operation.
 */
struct CurveData {
    /**
     * @brief Polynomial degree of the original spline.
     */
    unsigned degree_ = 0;
    /**
     * @brief Full knots, potentially collapsed or nonfinite after reversal.
     */
    std::vector<double> knots_;
    /**
     * @brief Homogeneous points in the output order.
     */
    std::vector<glm::dvec4> controls_;
};

/**
 * @brief An immutable rational curve, with homogeneous controls ordered by increasing parameter.
 */
class Curve {
public:

    /**
     * @brief Copies a spline profile in homogeneous coordinates.
     * @param basis Validated parameter space.
     * @param controls Entries (xw, yw, zw, w) in control order.
     * @return An owned curve for a matching finite polygon.
     */
    [[nodiscard]] static std::optional<Curve> Create(
        const Basis&                basis,
        std::span<const glm::dvec4> controls);

    /**
     * @brief Creates a clamped curve from Euclidean controls, dropping exactly constant weights.
     * @param basis Full parameter space with no internal breaks.
     * @param controls Unweighted XYZ and weight W, each weight in [0.001, 100].
     * @return Owned curve or no value for unsupported input.
     */
    [[nodiscard]] static std::optional<Curve> FromEuclidean(
        Basis                   basis,
        std::vector<glm::dvec4> controls);

    /**
     * @brief Validates and transfers a complete basis and homogeneous polygon.
     * @param basis Owned spline space.
     * @param controls Weighted coordinates in knot order.
     * @return Curve retaining both allocations or no value if validation fails.
     */
    [[nodiscard]] static std::optional<Curve> Adopt(
        Basis&&                   basis,
        std::vector<glm::dvec4>&& controls);

    /**
     * @brief Constructs a polynomial line segment over the unit interval.
     * @param from Start position.
     * @param to End position, possibly identical to the start in raw spline data.
     * @return A degree-one spline or no curve for nonfinite coordinates.
     */
    [[nodiscard]] static std::optional<Curve> Line(const glm::dvec3& from, const glm::dvec3& to);

    /**
     * @brief Constructs a raw unit-domain line from a position and displacement.
     * @param from Start position.
     * @param displacement Vector to add to the start, including a possible zero displacement.
     * @return Degree-one spline or no curve for a nonfinite endpoint.
     */
    [[nodiscard]] static std::optional<Curve> LineFromVector(
        const glm::dvec3& from,
        const glm::dvec3& displacement);

    /**
     * @brief Constructs a noncollapsed segment for modeling.
     * @param from Start position.
     * @param to End position.
     * @return No curve for coincident or nonfinite endpoints.
     */
    [[nodiscard]] static std::optional<Curve> LineChecked(
        const glm::dvec3& from,
        const glm::dvec3& to);

    /**
     * @brief Constructs an exact circular arc composed of rational quadratic spans.
     * @param center Center of the circle.
     * @param radius Vector from the center to the start point.
     * @param normal Nonzero oriented plane normal perpendicular to the radius.
     * @param angle Signed turn in radians, at most one revolution.
     * @return Curve over [0,1] or no curve for invalid axes, radius or angle.
     */
    [[nodiscard]] static std::optional<Curve>
    Arc(const glm::dvec3& center, const glm::dvec3& radius, const glm::dvec3& normal, double angle);

    /**
     * @brief Constructs an arc with an explicit rational parameterization.
     * @param center Circle center.
     * @param radius Start vector from the center.
     * @param normal Oriented rotation axis.
     * @param angle Signed sweep in radians.
     * @param spans One to four spans, each shorter than half a turn.
     * @return A unit-domain spline or no value for invalid geometry or subdivision.
     */
    [[nodiscard]] static std::optional<Curve> Arc(
        const glm::dvec3& center,
        const glm::dvec3& radius,
        const glm::dvec3& normal,
        double            angle,
        unsigned          spans);

    /**
     * @brief Reads the knot space.
     * @return Borrow valid until this curve is modified or destroyed.
     */
    [[nodiscard]] const Basis& Space() const noexcept {
        return basis_;
    }

    /**
     * @brief Reads the homogeneous coordinates.
     * @return Borrow valid until this curve is modified or destroyed.
     */
    [[nodiscard]] std::span<const glm::dvec4> Controls() const noexcept {
        return controls_;
    }

    /**
     * @brief Tests the end controls and their weights at the control polygon scale.
     * @return True if an angular sweep may wrap its profile parameter.
     */
    [[nodiscard]] bool IsClosed() const noexcept;

    /**
     * @brief Evaluates one position with end-span continuation.
     * @param t Native curve parameter.
     * @return Cartesian position or no value at a projective pole.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(double t) const noexcept;

    /**
     * @brief Computes the position and rational derivatives through the requested order.
     * @param t Native curve parameter.
     * @param order Last derivative to evaluate in [0,4].
     * @param left Choose the left limit at an interior knot.
     * @return Cartesian derivatives starting at order zero, higher entries zeroed, or failure.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec3, 5>>
    Jet(double t, unsigned order = 2, bool left = false) const noexcept;

    /**
     * @brief Reads both limiting first derivatives, including at tangent breaks.
     * @param t Finite native parameter.
     * @return Left then right derivative, or failure if either is undefined.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> Sides(double t) const noexcept;

    /**
     * @brief Refines the polygon without changing the curve.
     * @param t Knot to insert inside the active interval.
     * @return Refined curve or no value for an unsupported multiplicity.
     */
    [[nodiscard]] std::optional<Curve> Insert(double t) const;

    /**
     * @brief Extracts a piece without rescaling its parameter.
     * @param start First parameter, inclusive.
     * @param end Greater last parameter, inclusive.
     * @return Clamped piece inside the active interval or failure.
     */
    [[nodiscard]] std::optional<Curve> Segment(double start, double end) const;

    /**
     * @brief Cuts at the first knot within one millionth of the domain length or at t.
     * @param t Interior parameter.
     * @return Both pieces in parameter order or no result.
     */
    [[nodiscard]] std::optional<std::pair<Curve, Curve>> Split(double t) const;

    /**
     * @brief Relocates a closed curve's seam while retaining its native period and shape.
     * @param start Interior parameter at which to begin the new turn.
     * @return One clamped turn or failure if the seam is open or cannot be represented.
     */
    [[nodiscard]] std::optional<Curve> Restart(double start) const;

    /**
     * @brief Extracts the exact rational Bezier spans in increasing parameter order.
     * @return One curve per positive span, empty on failure.
     */
    [[nodiscard]] std::vector<Curve> BezierPieces() const;

    /**
     * @brief Returns the full reversed spline before validating its knot vector.
     * @return Raw data including any arithmetic overflow or collapsed knots.
     */
    [[nodiscard]] CurveData ReversedData() const;

    /**
     * @brief Reverses the polygon and reflects knots within the outer knot interval.
     * @return The SMLib curve with the original outermost knots.
     * @throws std::domain_error If the reflected knots cannot form a valid basis.
     */
    [[nodiscard]] Curve Reversed() const;

    /**
     * @brief Checks that reversal preserves distinct intervals and endpoint support.
     * @return Reversed curve or no value on an invalid basis, skipped end span or collapsed
     * interval.
     */
    [[nodiscard]] std::optional<Curve> ReversedChecked() const;

private:

    /**
     * @brief Adopts validated spline data.
     * @param basis Space of the supplied control polygon.
     * @param controls Homogeneous points transferred into the curve.
     */
    Curve(Basis basis, std::vector<glm::dvec4>&& controls);

    /**
     * @brief Curve knots and one homogeneous control per basis function.
     */
    Basis                   basis_;
    std::vector<glm::dvec4> controls_;
};

/**
 * @brief Borrows a curve and its increasing native interval for the duration of a query.
 */
using CurveInterval = std::pair<std::reference_wrapper<const Curve>, glm::dvec2>;

}

#endif
