/**
 * @file line-split.cc
 * @brief Locates planar edge splits without changing either input edge.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "line-split.h"

#include "arc.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Locates distinct interior cuts along a directed segment.
 * @param edge Segment endpoints.
 * @param points Borrowed candidate vertices.
 * @param tolerance Maximum perpendicular error and endpoint exclusion in model units.
 * @return Increasing interior parameters, empty on invalid input.
 */
std::vector<double>
PointsAlongSegment(const PlanarLine& edge, std::span<const glm::dvec2> points, double tolerance) {
    const auto d      = edge[1] - edge[0];
    const auto length = SketchDistance(edge[0], edge[1]);
    if (!(length > tolerance && tolerance >= 0. && std::isfinite(length))) {
        return {};
    }
    std::vector<double> result;
    const double        squared = length * length, allowance = tolerance * length;
    for (auto p : points) {
        const auto   offset    = p - edge[0];
        const double parameter = glm::dot(offset, d) / squared;
        if (parameter * length > tolerance && (1. - parameter) * length > tolerance &&
            std::abs(offset.x * d.y - offset.y * d.x) <= allowance) {
            result.push_back(parameter);
        }
    }
    std::sort(result.begin(), result.end());

    /*
     * Compare against the last retained cut so a dense cluster cannot
     * collapse a sequence whose first and last points are far apart.
     */
    std::size_t used = 0;
    for (double t : result) {
        if (!used || (t - result[used - 1]) * length > tolerance) {
            result[used++] = t;
        }
    }
    result.resize(used);
    return result;
}

/**
 * @brief Tests a reversed mate and suggests missing support cuts.
 * @param support Directed edge to split.
 * @param mate Oppositely directed segment.
 * @param existing Borrowed parameters already present on the support.
 * @param tolerance Positive distance tolerance.
 * @return Both projected endpoints and new cuts, or no value when no split is needed.
 */
std::optional<OpposedSplits> OpposedSegmentSplits(
    const PlanarLine&       support,
    const PlanarLine&       mate,
    std::span<const double> existing,
    double                  tolerance) noexcept {
    const auto   d      = support[1] - support[0];
    const double length = SketchDistance(support[0], support[1]), squared = glm::dot(d, d);
    if (!(tolerance > 0. && length > tolerance && std::isfinite(squared) &&
          glm::dot(d, mate[1] - mate[0]) < 0.)) {
        return {};
    }
    OpposedSplits result{};
    for (std::size_t i = 0; i < 2; ++i) {
        const double t  = glm::dot(mate[i] - support[0], d) / squared;
        result.feet_[i] = support[0] + std::clamp(t, 0., 1.) * d;
        if (!(SketchDistance(mate[i], result.feet_[i]) < tolerance)) {
            return {};
        }
        const auto separate = [&](double s) { return std::abs(s - t) * length >= tolerance; };
        if (t * length > tolerance && (1. - t) * length > tolerance &&
            (!result.cuts_[0] || separate(*result.cuts_[0])) &&
            std::all_of(existing.begin(), existing.end(), separate)) {
            result.cuts_[i] = t;
        }
    }
    if (!result.cuts_[0] && !result.cuts_[1]) {
        return {};
    }
    return result;
}

}
