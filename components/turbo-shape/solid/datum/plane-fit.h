/**
 * @file plane-fit.h
 * @brief Fits an oriented plane to finite model samples.
 * @details C++20 adaptation of NVIDIA smgu_BestFitPlaneToPoints. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_PLANE_FIT_H
#define TS_SOLID_DATUM_PLANE_FIT_H

#include <optional>
#include <span>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Dimension classification from the SMLib point, line and plane passes.
 */
enum class PointSetType {
    /**
     * @brief No input positions.
     */
    EMPTY = 1,
    /**
     * @brief All positions are close to the centroid.
     */
    POINT,
    /**
     * @brief The line pass met the supplied tolerance.
     */
    LINEAR,
    /**
     * @brief The largest signed plane gap is within tolerance.
     */
    PLANAR,
    /**
     * @brief The fitted plane exceeds the signed gap threshold.
     */
    SCATTERED
};

/**
 * @brief Full point set classification and original fitting diagnostics.
 */
struct PlaneFit {
    /**
     * @brief Classification from the last fitting stage.
     */
    PointSetType type_ = PointSetType::EMPTY;

    /**
     * @brief Center and either a unit plane normal, a line direction or zero.
     */
    glm::dvec3 point_{}, normal_{};

    /**
     * @brief Reference gap and maximum distance from the center in model units.
     * @details Plane gap is one-sided. It cannot certify an absolute distance bound.
     */
    double gap_ = 0., radius_ = 0.;

    /**
     * @brief Tests whether the result supplies a plane normal.
     * @details SMLib can classify collinear samples as planar. Check rank separately.
     * @return True for planar and scattered classifications.
     */
    [[nodiscard]] bool HasPlane() const noexcept {
        return type_ == PointSetType::PLANAR || type_ == PointSetType::SCATTERED;
    }
};

/**
 * @brief Fits the original three-stage least-squares model without heap allocations.
 * @param points Borrowed finite positions in accumulation order.
 * @param tolerance Nonnegative classification distance.
 * @return All fitting diagnostics or no value for invalid input or numerical failure.
 */
[[nodiscard]] std::optional<PlaneFit> FitPointSet(
    std::span<const glm::dvec3> points,
    double                      tolerance) noexcept;

/**
 * @brief Selects the plane-bearing results of FitPointSet.
 * @param points Borrowed model positions in accumulation order.
 * @param tolerance Nonnegative model tolerance.
 * @return Center, normal and gaps, absent for empty, point-sized or linear results and errors.
 */
[[nodiscard]] std::optional<PlaneFit> BestFitPlane(
    std::span<const glm::dvec3> points,
    double                      tolerance) noexcept;

}

#endif
