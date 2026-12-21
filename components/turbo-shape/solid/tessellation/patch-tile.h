/**
 * @file patch-tile.h
 * @brief Conforms adaptive parameter rows across exact neighboring tensor faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_PATCH_TILE_H
#define TS_SOLID_TESSELLATION_PATCH_TILE_H

#include "grid.h"
#include "solid/topo/boundary.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief One face's working grid and local render samples, unused for planes.
 */
struct PatchTile {
    /**
     * @brief Native parameter lines retained between refinement passes.
     */
    std::array<std::vector<double>, 2> lines_;

    /**
     * @brief Render vertices in row-major order, with local pole welding.
     */
    RenderMesh mesh_;

    /**
     * @brief Requests resampling when neighboring faces introduce grid lines.
     */
    bool dirty_ = false;
};

/**
 * @brief Samples a circular fillet using its fitted edge stations.
 * @param shell Bound shell.
 * @param face Index of the support.
 * @param grid Receives connectivity dimensions.
 * @param options Remaining mesh budget.
 * @param tile Shared stations and packed samples.
 * @return Meshing status before connectivity.
 */
[[nodiscard]] MeshStatus SampleBand(
    const Boundary&            shell,
    unsigned                   face,
    Grid&                      grid,
    const TessellationOptions& options,
    PatchTile&                 tile);

/**
 * @brief Synchronizes all sampling lines through their shared spatial edge parameters.
 * @param shell Validated curved shell.
 * @param options Chord error after reserving the seam budget.
 * @param tiles Output tile per shell face.
 * @return Success when no seam needs more samples.
 */
[[nodiscard]] MeshStatus AlignTiles(
    const Boundary&            shell,
    const TessellationOptions& options,
    std::vector<PatchTile>&    tiles);

/**
 * @brief Returns the coordinates along one side in increasing native surface order.
 * @param shell Complete shell.
 * @param tiles One tile per face.
 * @param use Tensor-side use.
 * @return Native sampling line.
 */
[[nodiscard]] inline const std::vector<double>&
SideLine(const Boundary& shell, const std::vector<PatchTile>& tiles, unsigned use) noexcept {
    const auto face = shell.loops_[shell.uses_[use].loop_].face_;
    return tiles[face].lines_[shell.geometry_->sides_[use] < 2 ? 0 : 1];
}
}

}

#endif
