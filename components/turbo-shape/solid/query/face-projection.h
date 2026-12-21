/**
 * @file face-projection.h
 * @brief Projects onto a bounded face support in the original parameterization.
 * @details C++20 adaptation of SolidCore face_evaluation and NVIDIA SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_PROJECTION_H
#define TS_SOLID_QUERY_FACE_PROJECTION_H

#include "solid/surface/surface.h"

#include <array>
#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Outcome of one bounded local solve, independent of other requests.
 */
enum class ProjectionStatus {
    /**
     * @brief The parameter steps met the settling test.
     */
    SUCCESS,
    /**
     * @brief Missing support, invalid parameter box or nonfinite request.
     */
    INVALID,
    /**
     * @brief The derivatives did not define an invertible update.
     */
    DEGENERATE,
    /**
     * @brief The iteration did not settle within the step budget.
     */
    NOT_CONVERGED,
    /**
     * @brief Surface evaluation failed or arithmetic overflowed.
     */
    EVALUATION
};

/**
 * @brief Local surface projection, valid only on successful convergence.
 */
struct SurfacePoint {
    /**
     * @brief Reason the solve stopped.
     */
    ProjectionStatus status_ = ProjectionStatus::INVALID;

    /**
     * @brief Face parameters, world position and distance in model units on success.
     */
    glm::dvec2 uv_{0.};
    glm::dvec3 point_{0.};
    double     distance_ = 0.;

    /**
     * @brief Number of attempted parameter updates.
     */
    unsigned steps_ = 0;

    /**
     * @brief Checks that the projection was resolved.
     * @return True when all result fields are valid.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == ProjectionStatus::SUCCESS;
    }
};

/**
 * @brief Retains a surface and its face parameter box for repeated local queries.
 * @details The solve ignores trim loops. A settled answer can be a boundary
 * or stationary point and does not certify a global distance minimum.
 */
class FaceProjection {
public:

    /**
     * @brief Prepares a face chart, converting scaled plane axes to the kernel units.
     * @param surface Immutable support, retained on success.
     * @param bounds Increasing U and V intervals in the native chart.
     * @return Query handle or no value for invalid bounds or unsupported plane axes.
     */
    [[nodiscard]] static std::optional<FaceProjection> Create(
        const Surface&                   surface,
        const std::array<glm::dvec2, 2>& bounds);

    /**
     * @brief Solves from a specified guess or the midpoint of the parameter box.
     * @param point Query in model coordinates.
     * @param guess Optional initial face parameters, clamped to the box.
     * @return Local answer or an explicit failure status.
     */
    [[nodiscard]] SurfacePoint Closest(glm::dvec3 point, std::optional<glm::dvec2> guess = {})
        const noexcept;

    /**
     * @brief Projects independent inputs into caller-owned records in source order.
     * @param points Model-space requests.
     * @param results One record per request, untouched on a size mismatch.
     * @param guesses Initial parameters or an empty span for midpoint starts.
     * @return False for inconsistent sizes. Each record reports its own outcome.
     */
    [[nodiscard]] bool Closest(
        std::span<const glm::dvec3> points,
        std::span<SurfacePoint>     results,
        std::span<const glm::dvec2> guesses = {}) const;

    /**
     * @brief Projects from the box midpoint without allocating intermediate result records.
     * @param points Model-space requests.
     * @param results Caller-owned optional positions, reset on individual failure.
     * @return False for a size mismatch without modifying any output.
     */
    [[nodiscard]] bool Points(
        std::span<const glm::dvec3>          points,
        std::span<std::optional<glm::dvec3>> results) const;

private:

    struct Solver;

    /**
     * @brief Creates a chart for validation by Create.
     */
    FaceProjection() = default;

    /**
     * @brief Shared analytic or tensor support.
     */
    Surface surface_;

    /**
     * @brief Scaled limits, unscaled midpoint and conversion to kernel coordinates.
     */
    glm::dvec2 low_{0.}, high_{0.}, middle_{0.}, scale_{1.};
};

}

#endif
