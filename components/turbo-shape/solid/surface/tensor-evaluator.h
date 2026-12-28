/**
 * @file tensor-evaluator.h
 * @brief Stores the current NURBS support in SMLib summation order.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_TENSOR_EVALUATOR_H
#define TS_SOLID_SURFACE_TENSOR_EVALUATOR_H

#include "domain.h"
#include "jet.h"
#include "tensor.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Query-local cache of Cartesian poles and original weights, with V varying fastest.
 */
class TensorEvaluator {
public:

    /**
     * @brief Native representation, independent of whether all weights happen to be one.
     */
    enum class Form {
        Rational,
        Polynomial
    };

    /**
     * @brief Borrows an immutable weighted control net for the duration of the search.
     * @param tensor Source tensor.
     * @param form Request direct basis products only for an explicitly unweighted source.
     */
    explicit TensorEvaluator(const Tensor& tensor, Form form = Form::Rational) noexcept;

    /**
     * @brief Identifies the source control net for analytic position evaluation.
     * @return Borrowed tensor used by the derivative cache.
     */
    [[nodiscard]] const Tensor& Net() const noexcept {
        return tensor_;
    }

    /**
     * @brief Computes a homogeneous tensor point with the N_SrfEvalPt basis recurrence.
     * @param net Weighted surface controls.
     * @param uv Native coordinates after periodic wrapping.
     * @param result Cartesian position.
     * @return False on a singular support or nonfinite result.
     */
    [[nodiscard]] static bool
    Position(const Tensor& net, glm::dvec2 uv, glm::dvec3& result) noexcept;

    /**
     * @brief Evaluates a point on the borrowed tensor independently of cached derivatives.
     * @param uv Native coordinates.
     * @param result Cartesian position.
     * @return True on success.
     */
    [[nodiscard]] bool Position(glm::dvec2 uv, glm::dvec3& result) const noexcept;

    /**
     * @brief Reports whether this evaluator uses native unweighted basis products.
     * @return True for an explicitly polynomial support with unit weights.
     */
    [[nodiscard]] bool Polynomial() const noexcept {
        return polynomial_;
    }

    /**
     * @brief Reuses homogeneous columns when evaluating a grid of positions.
     * @param net Weighted surface controls.
     * @param domain Parameter bounds and seam metadata.
     * @param u Requested columns.
     * @param v Requested rows.
     * @param output Row-major grid with zero derivative entries.
     * @return False if any position fails.
     */
    [[nodiscard]] static bool Positions(
        const Tensor&           net,
        const ParameterDomain&  domain,
        std::span<const double> u,
        std::span<const double> v,
        std::span<SurfaceJet>   output) noexcept;

    /**
     * @brief Computes the triangular SMLib derivative matrix through fourth order.
     * @param uv Native coordinates after periodic wrapping.
     * @param result Zero-initialized output table.
     * @return False on a singular denominator or overflow.
     */
    [[nodiscard]] bool Partials(glm::dvec2 uv, SurfacePartials& result) noexcept;

    /**
     * @brief Evaluates only the point and derivatives along an isoparametric curve.
     * @param axis Fixed coordinate, zero for U or one for V.
     * @param uv Native surface coordinates, clamped to the support.
     * @return Position, first and second derivatives or no value on numerical failure.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec3, 3>> IsoJet(int axis, glm::dvec2 uv) noexcept;

    /**
     * @brief Reduces first derivatives for a fixed U basis along a tensor column.
     * @param span Active U span of the borrowed tensor.
     * @param rows U basis values and first derivatives at this column.
     * @param v Generator coordinate, clamped to the native domain.
     * @return Jet in tensor reduction order, or no value for a nonfinite result.
     */
    [[nodiscard]] std::optional<SurfaceJet>
    Column(std::size_t span, const std::array<std::array<double, 17>, 3>& rows, double v) noexcept;

    /**
     * @brief Evaluates the end polynomial outside the domain during local point iteration.
     * @param u Native first coordinate.
     * @param v Native second coordinate.
     * @param second Include the second derivatives.
     * @param lower Select the lower parameter interval independently at U and V knots.
     * @return Point and derivatives on the selected polynomial.
     */
    [[nodiscard]] std::optional<SurfaceJet>
    Extrapolate(double u, double v, bool second, glm::bvec2 lower = glm::bvec2(false)) noexcept;

    /**
     * @brief Evaluates the upper triangle of the derivative matrix using the SMLib NL_LEFT
     * knot convention.
     * @param u Native first coordinate.
     * @param v Native second coordinate.
     * @param second Include the second derivatives.
     * @return Point and derivatives or no value on a singular denominator or overflow.
     */
    [[nodiscard]] std::optional<SurfaceJet> Evaluate(double u, double v, bool second) noexcept;

    /**
     * @brief Evaluates the SMLib second-order path with nonzero tangent recovery.
     * @param uv Parameters inside the natural domain.
     * @param lower Select the lower parameter interval on either knot line.
     * @return Repaired jet or no value when nearby tangents also vanish.
     */
    [[nodiscard]] std::optional<SurfaceJet> NonzeroTangents(
        glm::dvec2 uv,
        glm::bvec2 lower = glm::bvec2(false)) noexcept;

    /**
     * @brief Reuses identical parameter rows across a tile without regrouping pole sums.
     * @param domain Parameter bounds and seam metadata.
     * @param u Requested columns.
     * @param v Requested rows.
     * @param output Row-major storage of exactly u.size() times v.size() jets.
     * @param second Include the second derivatives.
     * @return False on invalid coordinates or an unevaluable sample.
     */
    [[nodiscard]] bool Grid(
        const ParameterDomain&  domain,
        std::span<const double> u,
        std::span<const double> v,
        std::span<SurfaceJet>   output,
        bool                    second) noexcept;

private:

    /**
     * @brief Reorders only the support touched by the current parameter pair.
     * @param us Active U span.
     * @param vs Active V span.
     */
    void Load(std::size_t us, std::size_t vs) noexcept;

    const Tensor&                   tensor_;
    std::size_t                     u_span_ = 0, v_span_ = 0;
    std::optional<SurfaceJet>       last_;
    double                          last_u_ = 0., last_v_ = 0.;
    bool                            second_ = false, polynomial_ = false;
    glm::bvec2                      last_lower_{false};
    std::array<glm::dvec4, 17 * 17> poles_;
};

}

#endif
