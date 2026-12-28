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
 * @param sources Optional scratch storage for wall origins.
 * @return A validated solid or an invalid candidate.
 */
[[nodiscard]] Body RebuildPlanes(
    const Body&                   body,
    std::span<const PlaneForm>    planes,
    std::span<const std::uint8_t> open,
    bool                          inward,
    std::vector<std::uint32_t>*   sources = nullptr);

/**
 * @brief Creates a shell with the generating face id of each planar output.
 * @param body Source solid.
 * @param open Removed face indices.
 * @param distance Signed displacement.
 * @param sources Optional temporary list of original face ids in output order.
 * @return Validated wall or an invalid body.
 */
[[nodiscard]] Body OffsetShell(
    const Body&                  body,
    std::span<const std::size_t> open,
    double                       distance,
    std::vector<std::uint32_t>*  sources);

/**
 * @brief Intersects the supports of a connected sheet and joins its free edges.
 * @param body Original solid retaining the sheet.
 * @param selected Original face indices in sheet order.
 * @param rim Original free edge indices in wall order.
 * @param low Inner signed offset.
 * @param high Outer signed offset.
 * @return Validated wall, with pairs of skins followed by one face per rim edge.
 */
[[nodiscard]] Body ThickenPlanes(
    const Body&                    body,
    std::span<const std::uint32_t> selected,
    std::span<const std::uint32_t> rim,
    double                         low,
    double                         high);

}

#endif
