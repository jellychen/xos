/**
 * @file wall-grid.h
 * @brief Samples curved axial trims and exchanges their true spatial edge parameters.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_WALL_GRID_H
#define TS_SOLID_TESSELLATION_WALL_GRID_H

#include "patch-tile.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Maps a sampling station to the shared curve parameter.
 * @param shell Curved boundary with monotone sides.
 * @param use Directed side of a tensor or axial support.
 * @param station Tile coordinate along that side.
 * @return Native curve parameter or no result on failure.
 */
[[nodiscard]] std::optional<double>
EdgeParameter(const Boundary& shell, unsigned use, double station) noexcept;

/**
 * @brief Maps a curve parameter onto an adjacent grid.
 * @param shell Curved boundary with monotone sides.
 * @param use Directed side of a tensor or axial support.
 * @param t Parameter of the shared curve.
 * @return Tile coordinate or no result on failure.
 */
[[nodiscard]] std::optional<double>
EdgeStation(const Boundary& shell, unsigned use, double t) noexcept;

/**
 * @brief Refines a ruled grid between varying longitudinal limits.
 * @param shell Validated curved shell.
 * @param face Index of a trimmed linear axial surface.
 * @param grid Connectivity descriptor to populate.
 * @param options Error and resource limits.
 * @param tile Retained sampling lines and output streams.
 * @return Success only after checking both rails and the interior triangles.
 */
[[nodiscard]] MeshStatus SampleWall(
    const Boundary&            shell,
    unsigned                   face,
    Grid&                      grid,
    const TessellationOptions& options,
    PatchTile&                 tile);

}

#endif
