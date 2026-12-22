/**
 * @file wire.h
 * @brief Shares spatial span evaluation between sweep direction and side queries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_WIRE_H
#define TS_SOLID_SPLIT_WIRE_H

#include "swept-curve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Checks the span count, endpoints, control weights and sweep representation.
 * @param wire Borrowed ordered spans with a nonzero direction.
 * @return Valid wire with unit direction, otherwise no value.
 */
[[nodiscard]] std::optional<SweptCurve> CheckedWire(SweptCurve wire) noexcept;

/**
 * @brief Evaluates the start or end of a validated wire span.
 * @param span Checked segment.
 * @param end Select the last point instead of the first.
 * @return Position in model units.
 */
[[nodiscard]] glm::dvec3 WireEnd(const PlacedSegment& span, bool end) noexcept;

/**
 * @brief Finds an endpoint direction in order of travel.
 * @param span Checked segment.
 * @param end Select the end tangent.
 * @return Unit tangent or no value at a stationary point.
 */
[[nodiscard]] std::optional<glm::dvec3> WireTangent(const PlacedSegment& span, bool end) noexcept;

/**
 * @brief Computes the spatial path length for relative chord tolerances.
 * @param spans Checked wire segments.
 * @return Model length with rational spans integrated on sixteen intervals.
 */
[[nodiscard]] double WireLength(std::span<const PlacedSegment> spans) noexcept;

/**
 * @brief Emits each chord endpoint once in chain order.
 * @param spans Nonempty validated chain.
 * @param tolerance Chord tolerance in model units.
 * @param limit Stop if appending another point would exceed this count.
 * @return Ordered samples, empty if the limit is exceeded or evaluation fails.
 */
[[nodiscard]] std::vector<glm::dvec3>
WireSamples(std::span<const PlacedSegment> spans, double tolerance, std::size_t limit);

/**
 * @brief Tests winding and nonadjacent intersections in a view along the sweep.
 * @param points Closed chain including the repeated endpoint.
 * @param direction Viewing direction.
 * @return True for positive winding, false for negative and empty for ambiguity.
 */
[[nodiscard]] std::optional<bool> WireTurn(
    std::span<const glm::dvec3> points,
    glm::dvec3                  direction);

}

#endif
