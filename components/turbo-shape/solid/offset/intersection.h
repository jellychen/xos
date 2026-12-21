/**
 * @file intersection.h
 * @brief Rebuilds planar neighborhoods after a support change.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_OFFSET_INTERSECTION_H
#define TS_SOLID_OFFSET_INTERSECTION_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Intersects all changed planes at shared corners and optionally stitches an open wall.
 * @param body Source planar solid.
 * @param planes New oriented supports in original face order.
 * @param open Empty for a face edit or one flag per source face.
 * @param inward Use the moved shell as the inner layer.
 * @return A validated solid or an invalid candidate.
 */
[[nodiscard]] Body RebuildPlanes(
    const Body&                   body,
    std::span<const PlaneForm>    planes,
    std::span<const std::uint8_t> open,
    bool                          inward);

}

#endif
