/**
 * @file drop-span.h
 * @brief Builds a regular UV trim from accepted curve projections.
 */

#ifndef TS_SOLID_QUERY_DROP_SPAN_H
#define TS_SOLID_QUERY_DROP_SPAN_H

#include "drop-jet.h"
#include "solid/curve/curve.h"

#include <optional>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A projected interval with independent one-sided derivatives at its ends.
 */
struct DropSpan {
    /**
     * @brief Ordered endpoints after the projection accuracy test.
     */
    DropJet start_, end_;

    /**
     * @brief Joins a continuous run of regular projections into one cubic UV curve.
     * @param spans Accepted regular spans, excluding singularity and seam splits.
     * @param low Lower corner of the native UV domain.
     * @param high Upper corner of the native UV domain.
     * @param tolerance Distance per coordinate for aligning boundary tangents.
     * @return A trimmed curve or no value for invalid, discontinuous or oversized input.
     */
    [[nodiscard]] static std::optional<Curve>
    Join(std::span<const DropSpan> spans, glm::dvec2 low, glm::dvec2 high, glm::dvec2 tolerance);
};

}

#endif
