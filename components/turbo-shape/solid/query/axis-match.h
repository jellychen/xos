/**
 * @file axis-match.h
 * @brief Shared-axis result and diagnostic selection.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_AXIS_MATCH_H
#define TS_SOLID_QUERY_AXIS_MATCH_H

#include "face-surface.h"
#include "solid/curve/plane-section.h"

#include <functional>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief A body reference and one zero-based face number.
 */
using AxisFace = std::pair<std::reference_wrapper<const Body>, std::size_t>;

/**
 * @brief Outcome of the ordered shared-axis search.
 */
enum class AxisStatus {
    /**
     * @brief A candidate was verified against every selection.
     */
    ABOUT,

    /**
     * @brief No cylinder, cone or torus determined an axis.
     */
    UNDETERMINED,

    /**
     * @brief Each proposed axis failed a meridian test.
     */
    NOT_ABOUT,

    /**
     * @brief An analytic support could not be proved.
     */
    UNPROVED,

    /**
     * @brief Missing body, bad face index, tolerance or extent.
     */
    INVALID
};

/**
 * @brief A rotation axis or the cause of an unsuccessful search.
 */
struct AxisMatch {
    /**
     * @brief Search outcome.
     */
    AxisStatus status_ = AxisStatus::INVALID;

    /**
     * @brief Verified line when the outcome is ABOUT.
     */
    RotationAxis axis_{};

    /**
     * @brief Selection index that supplied the line or first prevented verification.
     */
    std::optional<std::size_t> selection_;
};

/**
 * @brief Finds a shared axis using two independent meridian planes per candidate.
 * @param faces Ordered selections from one or several bodies.
 * @param tolerance Positive zone tolerance.
 * @return Matched axis, first incompatible selection or reason for uncertainty.
 */
[[nodiscard]] AxisMatch CommonAxis(
    std::span<const AxisFace> faces,
    double                    tolerance = ZoneTolerance());

}

#endif
