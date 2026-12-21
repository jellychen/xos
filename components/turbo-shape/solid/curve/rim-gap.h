/**
 * @file rim-gap.h
 * @brief Checks the continuous separation of fitted and native rational boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RIM_GAP_H
#define TS_SOLID_CURVE_RIM_GAP_H

#include "rational-curve-view.h"

#include <limits>

namespace XOS::TS::Solid {

/**
 * @brief Logical rim interval and a clamped, unit-domain chain of rational Bezier spans.
 */
using RimPiece = std::pair<glm::dvec2, RationalCurveView>;

/**
 * @brief Only CERTIFIED allows the caller to rely on the geometric distance bound.
 */
enum class RimStatus {
    CERTIFIED,
    UNRESOLVED,
    INVALID,
    TOO_LARGE
};

/**
 * @brief Result of a continuous boundary comparison, independent of shell connectivity.
 */
struct RimProof {
    /**
     * @brief Outcome of validation, subdivision and the caller's work limit.
     */
    RimStatus status_ = RimStatus::INVALID;

    /**
     * @brief Displacement upper bound in model units, infinite on failure.
     */
    double gap_ = std::numeric_limits<double>::infinity();

    /**
     * @brief Tests whether the entire boundary was certified.
     * @return True only when the requested tolerance was proved.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == RimStatus::CERTIFIED;
    }
};

/**
 * @brief Bounds the rational gap over the entire shared unit domain.
 * @param first Fitted restrictions whose intervals partition the unit rim.
 * @param second Complete fitted rim in the other parameterization.
 * @param reversed Reverse the corresponding logical rim before comparing.
 * @param tolerance Positive model-space gap limit at most one.
 * @param work Remaining operation budget, debited even on failure.
 * @return Certified upper bound or a distinct failure status.
 */
[[nodiscard]] RimProof RationalRimGap(
    std::span<const RimPiece> first,
    std::span<const RimPiece> second,
    std::array<bool, 2>       reversed,
    double                    tolerance,
    std::size_t&              work);

/**
 * @brief Bounds the rational gap over the entire shared unit domain.
 * @param first Fitted restrictions whose intervals partition the unit rim.
 * @param native Clamped unit-domain curve with at most 512 positive-weight controls.
 * @param reversed Reverse the corresponding logical rim before comparing.
 * @param tolerance Positive model-space gap limit at most one.
 * @param work Remaining operation budget, debited even on failure.
 * @return Certified upper bound or a distinct failure status.
 */
[[nodiscard]] RimProof RationalRimToNativeGap(
    std::span<const RimPiece> first,
    RationalCurveView         native,
    std::array<bool, 2>       reversed,
    double                    tolerance,
    std::size_t&              work);

}

#endif
