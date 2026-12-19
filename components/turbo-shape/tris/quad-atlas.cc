/**
 * @file quad-atlas.cc
 * @brief Extracts provisional polygon grids from independently parameterized closed islands.
 */

#include "quad-atlas.h"

#include "quad-lines.h"
#include "quad-patch.h"

#include <cmath>
#include <numbers>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Runs the complete contour, hole, smoothing and valence sequence on a solved cover.
 * @param vertices Output provisional point coordinates.
 * @param polygons Output polygon rings including residual non-quads.
 * @return Whether extraction produced a nonempty candidate.
 */
bool Atlas::Extract(std::vector<Vec>& vertices, std::vector<std::vector<Index>>& polygons) const {
    GridPatch patch(mesh_);
    {
        GridLines lines(*this);
        if (!lines.Trace()) {
            return false;
        }
        lines.ContinueLines();
        lines.Simplify();
        lines.Cells(patch.faces_);
        patch.points_ = std::move(lines.points_);
    }
    patch.Fill();
    patch.Clean();
    patch.Smooth();
    patch.Split(7);
    patch.Split(6);
    patch.Strips();
    patch.Pentagons();
    patch.Rotate();
    patch.ConvertFans();
    patch.Diagonals();
    patch.Doublets();
    patch.MergeFans();
    patch.Corners();
    patch.SplitFans();
    patch.EdgePairs();
    if (patch.faces_.empty()) {
        return false;
    }
    vertices = std::move(patch.points_);
    polygons = std::move(patch.faces_);
    return true;
}

/**
 * @brief Parameterizes all closed components using one surface-area sampling interval.
 * @param source Oriented, prepared input field.
 * @param targetTriangles Requested triangle density before extraction.
 * @param receive Callback receiving each solved cover in component discovery order.
 * @return False for invalid input, failed solves or a rejected component.
 */
bool Atlas::Solve(const Field& source, size_t targetTriangles, const Receiver& receive) {
    const auto count = source.normals_.size();
    if (!count || !targetTriangles || !receive || source.corners_.size() != 3 * count ||
        source.twin_.size() != source.corners_.size() || count >= UINT32_MAX / 3) {
        return false;
    }
    const auto triangleArea = [&](Index f) {
        const auto vertex = [&](Index i) { return source.points_[source.corners_[3 * f + i]]; };
        return .5 * glm::length(glm::cross(vertex(1) - vertex(0), vertex(2) - vertex(0)));
    };
    double area = 0;
    for (Index e = 0; e < source.corners_.size(); ++e) {
        auto twin = source.twin_[e];
        if (twin == e || twin >= source.twin_.size() || source.twin_[twin] != e ||
            source.corners_[e] >= source.points_.size()) {
            return false;
        }
        if (e % 3 == 2) {
            area += triangleArea(e / 3);
        }
    }
    const double       interval = std::sqrt((area / double(targetTriangles)) / (.86602540378 * .5));
    std::vector<bool>  seen(count);
    std::vector<Index> island;
    for (Index seed = 0; seed < count; ++seed) {
        if (seen[seed]) {
            continue;
        }
        island.assign(1, seed);
        seen[seed] = true;
        for (size_t j = 0; j < island.size(); ++j) {
            const auto f = island[j];
            for (Index e = f * 3; e < f * 3 + 3; ++e) {
                const auto next = source.twin_[e] / 3;
                if (!seen[next]) {
                    seen[next] = true;
                    island.push_back(next);
                }
            }
        }
        /*
         * A dense component enters the regularized reduction at eight
         * times its share of the target. A contraction can create a
         * repeated halfedge. Never feed that adjacency to a fan walk.
         */
        double localArea = 0;
        for (auto f : island) {
            localArea += triangleArea(f);
        }
        const double share = localArea / (interval * interval * .86602540378 * .5);
        const Field* input = &source;
        Field        reduced;
        if (share >= 1 && island.size() >= 8 * share &&
            Thin(source, island, size_t(4 * share), reduced)) {
            if (!reduced.Prepare(1, false, false, false)) {
                return false;
            }
            island.resize(reduced.normals_.size());
            std::iota(island.begin(), island.end(), 0u);
            input = &reduced;
        }

        Atlas cover;
        cover.sharp_ = std::numbers::pi / 2;
        if (!cover.Resample(*input, island, interval) || !cover.Orient() || !cover.CorrectCurl() ||
            !cover.Integrate() || !receive(cover)) {
            return false;
        }
    }
    return true;
}
}
