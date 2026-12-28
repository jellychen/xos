/**
 * @file variable-trace.h
 * @brief Traces the equal offsets of a planar pair in axial and radius coordinates.
 * @details Adapted from SMLib SmFilletIntersector and SmFilletSolver. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_TRACE_H
#define TS_SOLID_BLEND_VARIABLE_TRACE_H

#include "solid/curve/curve.h"

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>
#include <optional>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Spatial tolerance shared by the marching solver and the constrained skin fit.
 */
inline constexpr double kVariableApproximation = 4.e-5;

/**
 * @brief One centerline sample in the symmetry plane of a straight dihedral.
 */
struct VariableStation {
    /**
     * @brief Cumulative tangent-plane step, including endpoint corrections.
     */
    double parameter_ = 0.;
    /**
     * @brief Axial distance and signed law radius. The extended part may cross zero.
     */
    glm::dvec2 point_{};
    /**
     * @brief Derivative in the same coordinates, normalized in the centerline metric.
     */
    glm::dvec2 tangent_{};

    /**
     * @brief Independent transverse derivative when only one support clips a step.
     */
    double opposite_ = tangent_.y;

    /**
     * @brief Opposite contact and offset radius from an independent orthogonal solve.
     * Zero denotes the ordinary symmetric frame.
     */
    glm::dvec2 contact_{};

    /**
     * @brief Lifts the two transverse rates into a common cubic control triple.
     * @param span Positive outgoing or negative incoming parameter span.
     * @return Axial coordinate and both rail distances in the trace frame.
     */
    [[nodiscard]] glm::dvec3 RailControl(double span) const noexcept {
        // Preserve the existing symmetric fit when no one-sided clip occurred.
        if (opposite_ == tangent_.y) {
            const auto shared = point_ + (span / 3.) * tangent_;
            return {shared, shared.y};
        }
        const glm::dvec3 point{point_, point_.y}, rate{tangent_, opposite_};
        return point + rate * span / 3.;
    }
};

/**
 * @brief Divides the finite difference by the actual step before normalization.
 * @param forward Sample on the positive side or the current center.
 * @param backward Sample on the negative side or the current center.
 * @param step Positive parameter separation.
 * @return Unit tangent, or no value for invalid data or a singular difference.
 */
[[nodiscard]] std::optional<glm::dvec3>
VariableDifference(glm::dvec3 forward, glm::dvec3 backward, double step) noexcept;

/**
 * @brief Rescales a forward trial by the ratio of the new chord to the original chord.
 * @param previous Parameter at the accepted station.
 * @param trial Accumulated parameter before hitting the through point.
 * @param start Previous center in world space.
 * @param predicted Trial center before replacement.
 * @param through Recomputed center at the through point.
 * @return Positive corrected step, absent for a collapsed chord or invalid input.
 */
[[nodiscard]] std::optional<double> VariableThroughStep(
    double     previous,
    double     trial,
    glm::dvec3 start,
    glm::dvec3 predicted,
    glm::dvec3 through) noexcept;

/**
 * @brief Checks progress before through-point snapping and reduces a failed growth trial.
 * @param previous Last accepted curve parameter.
 * @param candidate New parameter before snapping, or empty for a failed trial.
 * @param step Signed enlarged step, divided by the growth factor on failure.
 * @return True when the point must be recomputed with the reduced step.
 */
[[nodiscard]] bool
RetryVariableStep(double previous, std::optional<double> candidate, double& step) noexcept;

/**
 * @brief Reorders whole stations and accumulates the original spans in reverse order.
 * @param stations Ordered samples with tangents in the fixed axial frame.
 */
void ReverseVariableTrace(std::span<VariableStation> stations) noexcept;

/**
 * @brief Balances a planar trace before interpolation, including out-of-stock samples.
 * @param law Complete scalar profile.
 * @param length Physical length of this edge.
 * @param metric Squared center displacement per unit radius.
 * @param width Shared support width measured in radii.
 * @param range Interval of this edge on the complete profile.
 * @param stations Ordered raw trace, consumed by the refinement pass.
 * @return Refined stations or an empty list for invalid input or failed correction.
 */
[[nodiscard]] std::vector<VariableStation> RefineVariableTrace(
    const Curve&                 law,
    double                       length,
    double                       metric,
    double                       width,
    glm::dvec2                   range,
    std::vector<VariableStation> stations);

/**
 * @brief Traces both directions from the first endpoint and balances neighboring cubic spans.
 * @param law Full profile in chain order.
 * @param length Physical edge length.
 * @param metric Squared length of the offset center per unit radius.
 * @param width Largest common support width expressed as a radius.
 * @param normalized Whether support UVs use a unit square.
 * @param edge Optional parameter interval assigned to this edge of the chain.
 * @param frame Axial unit vector, center offset per radius and spine origin as columns.
 * @param cumulative Rebuild trace parameters at each change of traversal direction.
 * @param capStep Test initial offset residuals and clipped outward trials at physical endpoints.
 * @return Parameter-ordered stations or an empty result on failure. Only discarded extensions
 * may reverse in axial position.
 */
[[nodiscard]] std::vector<VariableStation> VariableTrace(
    const Curve&              law,
    double                    length,
    double                    metric,
    double                    width,
    bool                      normalized = false,
    std::optional<glm::dvec2> edge       = {},
    const glm::dmat3&         frame      = glm::dmat3(1.),
    bool                      cumulative = false,
    bool                      capStep    = false);

}

#endif
