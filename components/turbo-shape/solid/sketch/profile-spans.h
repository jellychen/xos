/**
 * @file profile-spans.h
 * @brief Shares rational subdivision between parity and overlap tests.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_PROFILE_SPANS_H
#define TS_SOLID_SKETCH_PROFILE_SPANS_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {
namespace Detail {

using ProfileNet = std::array<glm::dvec3, 10>;

/**
 * @brief Reads rational spans and explicit joins in contour order.
 * @param loop Ordered sketch segments.
 * @param spans Destination, valid only on success.
 * @return False for invalid controls or an unrepresentable arc.
 */
[[nodiscard]] bool AppendSpans(
    std::span<const SketchSegment>        loop,
    std::vector<std::vector<glm::dvec3>>& spans);

/**
 * @brief Splits a rational span at its parameter midpoint.
 * @param points Two to ten homogeneous controls.
 * @param left First half.
 * @param right Second half.
 */
void SplitSpan(std::span<const glm::dvec3> points, ProfileNet& left, ProfileNet& right) noexcept;

}

}

#endif
