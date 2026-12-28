/**
 * @file patch-tile.cc
 * @brief Shares adaptive sampling stations through the native spatial curve on each seam.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-tile.h"

#include "wall-grid.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {

std::span<const double> PatchTile::Stations(const TrimGeometry& geometry, unsigned use)
    const noexcept {
    const auto& line = lines_[geometry.sides_[use] < 2 ? 0 : 1];
    if (!partitioned_) {
        return line;
    }
    const auto& nodes   = geometry.maps_[use].nodes_;
    const auto [lo, hi] = std::minmax(nodes.front().y, nodes.back().y);
    const auto first    = std::lower_bound(line.begin(), line.end(), lo);
    const auto last     = std::lower_bound(first, line.end(), hi);
    if (first == last || last == line.end() || *first != lo || *last != hi) {
        return {};
    }
    return {first, last + 1};
}

namespace {
/**
 * @brief Bounds the second derivative on each polynomial span by its derivative poles.
 * @param net Source tensor with unit weights.
 * @param d Direction of the sampled rows.
 * @return One bound per second derivative pole, empty for unsupported data.
 */
std::vector<double> Bending(const Tensor& net, int d) {
    const auto&         basis  = net.basis_[d];
    const auto          degree = basis.Degree();
    const auto          knots  = basis.Knots();
    const auto          stride = d ? net.basis_[0].Count() : 1;
    std::vector<double> bends(basis.Count(), 0.);
    for (std::size_t i = 0; i < net.controls_.size(); ++i) {
        const auto j = i / stride % basis.Count();
        if (net.controls_[i].w != 1.) {
            return {};
        }
        if (j < 2) {
            continue;
        }
        const auto width = knots[j + degree - 1] - knots[j];
        if (!(width > 0.)) {
            // A multiple knot may split the derivative into independent pieces.
            bends[j] = std::numeric_limits<double>::infinity();
            continue;
        }
        const auto derivative = [&](std::size_t index, std::size_t k) {
            const auto delta = glm::dvec3(net.controls_[index] - net.controls_[index - stride]);
            return double(degree) * delta / (knots[k + degree] - knots[k]);
        };
        const auto   step  = derivative(i, j) - derivative(i - stride, j - 1);
        const double bound = double(degree - 1) * glm::length(step) / width;
        if (!std::isfinite(bound)) {
            return {};
        }
        bends[j] = std::max(bends[j], bound);
    }
    return bends;
}

/**
 * @brief Replaces redundant interior samples by chords with a certified interpolation bound.
 * @details A univariate second derivative bound M on a span of width h limits chord error
 * to M h² / 8 for every fixed transverse parameter. Retain all knot stations, including
 * sharp breaks. Adaptive cell tests and seam alignment run after this initial reduction.
 * @param net Original polynomial chart.
 * @param d Axis of the sampled grid.
 * @param tolerance Remaining spatial budget.
 * @param line Sorted initial lines from a single-step grid, before edge partitioning.
 * @return Maximum chord allowance reserved on this axis.
 */
double ReduceStations(const Tensor& net, int d, double tolerance, std::vector<double>& line) {
    const auto& basis = net.basis_[d];
    const auto  p     = basis.Degree();
    if (p < 3 || basis.Count() < 2 * p + 1 || line.size() < 2) {
        return 0.;
    }
    const auto knots = basis.Knots();
    const auto bends = Bending(net, d);
    if (bends.empty()) {
        return 0.;
    }
    std::size_t write = 0, read = 0;
    double      allowance = 0.;
    for (std::size_t i = p; i < basis.Count(); ++i) {
        const double a = knots[i], b = knots[i + 1];
        if (!(b > a)) {
            continue;
        }
        const auto bound = *std::max_element(bends.begin() + i - p + 2, bends.begin() + i + 1);
        const auto error = bound * (b - a) * (b - a) / 8.;
        if (!(error <= tolerance / 16.)) {
            continue;
        }
        while (read < line.size() && line[read] <= a) {
            line[write++] = line[read++];
        }
        while (read < line.size() && line[read] < b) {
            ++read;
        }
        allowance = std::max(allowance, error);
    }
    if (read) {
        while (read < line.size()) {
            line[write++] = line[read++];
        }
        line.resize(write);
    }
    return allowance;
}

/**
 * @brief Bounds the speed of an unweighted tensor from its derivative control polygon.
 * @param net Clamped polynomial tensor.
 * @param d Axis of the proposed display merge.
 * @return Maximum speed or infinity if this bound does not apply.
 */
double StationSpeed(const Tensor& net, int d) noexcept {
    const auto& basis  = net.basis_[d];
    const auto  degree = basis.Degree();
    const auto  knots  = basis.Knots();
    const auto  stride = d ? net.basis_[0].Count() : 1;
    double      speed  = 0.;
    for (std::size_t i = 0; i < net.controls_.size(); ++i) {
        const auto& point = net.controls_[i];
        if (point.w != 1.) {
            return std::numeric_limits<double>::infinity();
        }
        const auto k = i / stride % basis.Count();
        if (k) {
            const auto width = knots[k + degree] - knots[k];
            const auto delta = glm::dvec3(point - net.controls_[i - stride]);
            const auto bound = degree * glm::length(delta) / width;
            if (!(width > 0. && std::isfinite(bound))) {
                return std::numeric_limits<double>::infinity();
            }
            speed = std::max(speed, bound);
        }
    }
    return speed;
}

/**
 * @brief Removes redundant float samples between nearly coincident smooth interior knots.
 * @details The original knots and all edge partitions remain in the B-rep. Only a pair of
 * isolated simple knots can share a station. Charge the derivative hull bound against the
 * chord budget before the usual adaptive checks and seam alignment.
 * @param net Source surface.
 * @param d Parameter direction to inspect.
 * @param tolerance Remaining chord budget.
 * @param line Initial full grid including every span sample.
 * @return Distance allowance for the discarded samples.
 */
double CompactStations(const Tensor& net, int d, double tolerance, std::vector<double>& line) {
    const auto& basis  = net.basis_[d];
    const auto  degree = basis.Degree();
    const auto  knots  = basis.Knots();
    const auto  range  = basis.Range();
    const auto  limit  = 16. * degree * std::numeric_limits<float>::epsilon() * (range.y - range.x);
    if (degree < 2 || line.empty() || basis.Count() <= degree + 2) {
        return 0.;
    }
    double      allowance = 0., speed = -1.;
    std::size_t read = 0, write = 0;
    for (std::size_t k = degree + 1; k + 1 < basis.Count(); ++k) {
        const auto a = knots[k], b = knots[k + 1];
        if (!(b > a && b - a < limit && a - knots[k - 1] > limit && knots[k + 2] - b > limit)) {
            continue;
        }
        if (speed < 0.) {
            speed = StationSpeed(net, d);
        }
        const double deviation = 2. * speed * (b - a);
        if (!(deviation <= tolerance / 16.)) {
            continue;
        }
        auto first = std::lower_bound(line.begin() + read, line.end(), a);
        auto end   = std::upper_bound(first, line.end(), b);
        if (first == end || *first != a || end[-1] != b) {
            continue;
        }
        const auto index = std::size_t(first - line.begin());
        while (read < index) {
            line[write++] = line[read++];
        }
        line[write++] = std::midpoint(a, b);
        read          = std::size_t(end - line.begin());
        allowance     = std::max(allowance, deviation);
    }
    if (read) {
        while (read < line.size()) {
            line[write++] = line[read++];
        }
        line.resize(write);
    }
    return allowance;
}

/**
 * @brief Seeds the grid with every internal vertex before transferring neighboring stations.
 * @param shell Validated shell and parameter maps.
 * @param face Current tensor support index.
 * @param grid Initial tensor bounds.
 * @param tile Tile whose natural sides may have interior topological vertices.
 * @return False if the support cannot be sampled as a connected grid.
 */
bool SeedPartitions(const Boundary& shell, unsigned face, const Grid& grid, PatchTile& tile) {
    const auto& g    = *shell.geometry_;
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        const auto next = shell.uses_[i].next_;
        if (g.sides_[i] != g.sides_[next]) {
            continue;
        }
        if (!tile.partitioned_) {
            for (int d = 0; d < 2; ++d) {
                tile.lines_[d] = grid.Initial(g.surfaces_[face], d);
                if (tile.lines_[d].empty()) {
                    return false;
                }
            }
            tile.partitioned_ = true;
        }
        const auto d = g.sides_[i] < 2 ? 0 : 1;
        tile.lines_[d].push_back(shell.uses_[next].uv_[d]);
    }
    if (tile.partitioned_) {
        for (auto& line : tile.lines_) {
            std::ranges::sort(line);
            line.erase(std::unique(line.begin(), line.end()), line.end());
        }
    }
    return true;
}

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
    const auto  source = SideLine(shell, tiles, a);
    if (source.size() < 2) {
        return false;
    }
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
                if (WorkScope::Cancelled()) {
                    return MeshStatus::CANCELLED;
                }
                const auto& surface = g.surfaces_[i];
                Grid        grid;
                tile.mesh_ = {};
                MeshStatus status;
                if (g.Band(i)) {
                    status = SampleBand(shell, i, grid, options, tile);
                } else if (const auto* net = std::get_if<Tensor>(surface.Form())) {
                    grid.bounds_ = {net->basis_[0].Range(), net->basis_[1].Range()};
                    grid.steps_  = {1, 1};
                    if (!pass && !SeedPartitions(shell, i, grid, tile)) {
                        return MeshStatus::TOPOLOGY;
                    }
                    if (!pass && !tile.partitioned_) {
                        for (int d = 0; d < 2; ++d) {
                            auto& line = tile.lines_[d];
                            line       = grid.Initial(surface, d);
                            tile.station_error_ +=
                                ReduceStations(*net, d, options.tolerance_, line);
                            tile.station_error_ +=
                                CompactStations(*net, d, options.tolerance_, line);
                        }
                    }
                    auto budget = options;
                    budget.tolerance_ -= tile.station_error_;
                    status = SamplePatch(surface, grid, budget, tile.mesh_, &tile.lines_);
                    tile.mesh_.deviation_ += tile.station_error_;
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
