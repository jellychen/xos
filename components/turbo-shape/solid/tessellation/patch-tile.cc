/**
 * @file patch-tile.cc
 * @brief Shares adaptive sampling stations through the native spatial curve on each seam.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-tile.h"

#include "wall-grid.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Transfers one face's knots to its neighbor without merging distinct source knots.
 * @param shell Original edge-use parameter maps.
 * @param tiles All active grids.
 * @param a Source side.
 * @param b Destination side.
 * @return False on invalid parameter coordinates or resource exhaustion.
 */
bool Transfer(const Boundary& shell, std::vector<PatchTile>& tiles, unsigned a, unsigned b) {
    const auto& g      = *shell.geometry_;
    auto&       target = tiles[shell.loops_[shell.uses_[b].loop_].face_];
    auto&       dest   = target.lines_[g.sides_[b] < 2 ? 0 : 1];
    const auto& source = SideLine(shell, tiles, a);
    /*
     * Height inversion includes both STEP placement roundoff and the
     * original spline's axial control rounding. Merge duplicate stations
     * below the shell resolution only for a projected side. Snap distance
     * and the actual packed triangles remain subject to the final audit.
     */
    const auto projected = [&](unsigned id) {
        return std::get_if<AxialForm>(
            g.surfaces_[shell.loops_[shell.uses_[id].loop_].face_].Form());
    };
    const auto e = std::max(
        (projected(a) || projected(b)) ? 1e-11 * (dest.back() - dest.front()) : 0.,
        64. * std::numeric_limits<double>::epsilon() *
            std::max({std::abs(dest.front()), std::abs(dest.back()), dest.back() - dest.front()}));
    std::vector<double> added;
    for (std::size_t j = 1; j + 1 < source.size(); ++j) {
        const auto t = EdgeParameter(shell, a, source[j]);
        const auto u = t ? EdgeStation(shell, b, *t) : std::nullopt;
        if (!u) {
            return false;
        }
        const auto it = std::lower_bound(dest.begin(), dest.end(), *u);
        if ((it == dest.end() || *it - *u > e) && (it == dest.begin() || *u - it[-1] > e)) {
            added.push_back(*u);
        }
    }
    if (!added.empty()) {
        if (added.size() + dest.size() > 65536) {
            return false;
        }
        dest.insert(dest.end(), added.begin(), added.end());
        std::sort(dest.begin(), dest.end());
        target.dirty_ = true;
    }
    return true;
}
}

/**
 * @brief Reuses the standalone patch sampler and refines shared lines to a fixed point.
 * @param shell Oriented candidate boundary.
 * @param options Sampling and triangle budgets.
 * @param tiles Output render tiles.
 * @return Success or a finite refinement failure.
 */
MeshStatus AlignTiles(
    const Boundary&            shell,
    const TessellationOptions& options,
    std::vector<PatchTile>&    tiles) {
    const auto& g = *shell.geometry_;
    tiles.resize(shell.faces_.size());
    for (unsigned i = 0; i < tiles.size(); ++i) {
        const auto first = shell.loops_[shell.faces_[i].first_].first_;
        tiles[i].dirty_  = g.sides_[first] < 4;
    }
    for (unsigned pass = 0; pass < 32; ++pass) {
        std::size_t count = 0;
        for (unsigned i = 0; i < tiles.size(); ++i) {
            auto& tile = tiles[i];
            if (tile.dirty_) {
                const auto& surface = g.surfaces_[i];
                Grid        grid;
                tile.mesh_ = {};
                MeshStatus status;
                if (g.Band(i)) {
                    status = SampleBand(shell, i, grid, options, tile);
                } else if (const auto* net = std::get_if<Tensor>(surface.Form())) {
                    grid.bounds_ = {net->basis_[0].Range(), net->basis_[1].Range()};
                    grid.steps_  = {1, 1};
                    status       = SamplePatch(surface, grid, options, tile.mesh_, &tile.lines_);
                } else {
                    status = SampleWall(shell, i, grid, options, tile);
                }
                if (status != MeshStatus::SUCCESS) {
                    return status;
                }
                const auto connected = grid.Connect(tile.mesh_);
                if (connected != MeshStatus::SUCCESS) {
                    return connected;
                }
                tile.dirty_ = false;
            }
            count += tile.mesh_.triangles_.size();
            if (count > options.max_triangles_) {
                return MeshStatus::BUDGET;
            }
        }
        for (const auto pair : shell.edges_) {
            if (g.sides_[pair.x] < 4 && g.sides_[pair.y] < 4 &&
                (!Transfer(shell, tiles, pair.x, pair.y) ||
                 !Transfer(shell, tiles, pair.y, pair.x))) {
                return MeshStatus::BUDGET;
            }
        }
        if (std::ranges::none_of(tiles, [](const auto& t) { return t.dirty_; })) {
            return MeshStatus::SUCCESS;
        }
    }
    return MeshStatus::BUDGET;
}
}

}
