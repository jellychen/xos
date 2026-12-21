/**
 * @file line-split.h
 * @brief Locates planar edge splits without changing either input edge.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_LINE_SPLIT_H
#define TS_SOLID_SKETCH_LINE_SPLIT_H

#include "solid/curve/linear-image.h"

#include <optional>
#include <span>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief A reversed mate projected onto its supporting edge.
 */
struct OpposedSplits {
    /**
     * @brief Nearest points on the support in mate order.
     */
    PlanarLine feet_;

    /**
     * @brief Interior parameters to insert, excluding existing splits.
     */
    std::array<std::optional<double>, 2> cuts_;
};

/**
 * @brief Locates distinct interior cuts along a directed segment.
 * @param edge Segment endpoints.
 * @param points Borrowed candidate vertices.
 * @param tolerance Maximum perpendicular error and endpoint exclusion in model units.
 * @return Increasing interior parameters, empty on invalid input.
 */
[[nodiscard]] std::vector<double>
PointsAlongSegment(const PlanarLine& edge, std::span<const glm::dvec2> points, double tolerance);

/**
 * @brief Tests a reversed mate and suggests missing support cuts.
 * @param support Directed edge to split.
 * @param mate Oppositely directed segment.
 * @param existing Borrowed parameters already present on the support.
 * @param tolerance Positive distance tolerance.
 * @return Both projected endpoints and new cuts, or no value when no split is needed.
 */
[[nodiscard]] std::optional<OpposedSplits> OpposedSegmentSplits(
    const PlanarLine&       support,
    const PlanarLine&       mate,
    std::span<const double> existing,
    double                  tolerance) noexcept;

}

#endif
