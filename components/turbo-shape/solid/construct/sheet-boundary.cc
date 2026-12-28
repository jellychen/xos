/**
 * @file sheet-boundary.cc
 * @brief Verifies planar chord separation and packs triangulated sheet faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sheet-boundary.h"
#include "planar-sheet.h"
#include "section.h"
#include "solid/curve/curve-partition.h"
#include "solid/tessellation/planar-mesh.h"

#include <numeric>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Builds a certified set of planar boundary polylines.
 * @param edges Original spatial curves.
 * @param chart Shared support plane.
 * @param cycles Directed uses for each ring.
 * @param limit Maximum chord height in model space.
 * @param rings Destination samples.
 * @param error Largest accepted chord error.
 * @param open One flag per chain, omitted for a set of closed rings.
 * @return True if the chord projections are monotone and the budget was met.
 */
bool SheetBoundary(
    std::span<const Curve>                edges,
    const PlanarChart&                    chart,
    std::span<const PlaneLoops::Cycle>    cycles,
    double                                limit,
    std::vector<std::vector<glm::dvec2>>& rings,
    double&                               error,
    std::span<const unsigned char>        open) {
    if (!open.empty() && open.size() != cycles.size()) {
        return false;
    }
    rings.resize(cycles.size());
    std::size_t         total = 0;
    std::vector<double> turns;
    for (std::size_t i = 0; i < cycles.size(); ++i) {
        auto& ring = rings[i];
        ring.clear();
        turns.clear();
        for (const auto& [id, forward] : cycles[i]) {
            const auto& edge = edges[id];
            const auto point = [&](glm::dvec4 p) { return SheetPoint(chart, glm::dvec3(p) / p.w); };
            const auto poles = edge.Controls();
            if (poles.size() == 2) {
                if (total + ring.size() >= 262144) {
                    return false;
                }
                turns.push_back(0.);
                ring.push_back(point(forward ? poles.front() : poles.back()));
                continue;
            }
            const auto first  = ring.size();
            const auto range  = edge.Space().Range();
            double     cursor = range.x;
            bool       valid  = true;
            const auto visit  = [&](glm::dvec2 span, double, std::span<const glm::dvec4> row) {
                const auto a = point(row.front()), b = point(row.back()), axis = b - a;
                const auto square = glm::dot(axis, axis);
                if (!valid || !(square > 0.) || span.x != cursor || total + ring.size() >= 262144) {
                    valid = false;
                    return;
                }
                cursor               = span.y;
                double     last      = 0.;
                double     turn      = 0.;
                const auto direction = axis / std::sqrt(square);
                auto       previous  = a;
                for (const auto p : row.subspan(1, row.size() - 2)) {
                    const auto delta = point(p) - a;
                    const auto t     = glm::dot(axis, delta) / square;
                    if (!(last <= t && t <= 1.)) {
                        valid = false;
                        return;
                    }
                    const auto side = point(p) - previous;
                    if (glm::dot(side, side) > 0.) {
                        turn = std::max(turn, glm::length(glm::normalize(side) - direction));
                    }
                    previous = point(p);
                    last     = t;
                    error    = std::max(error, glm::length(delta - t * axis));
                }
                const auto side = b - previous;
                if (glm::dot(side, side) > 0.) {
                    turn = std::max(turn, glm::length(glm::normalize(side) - direction));
                }
                turns.push_back(turn);
                ring.push_back(forward ? a : b);
            };
            CurvePartition split(15., visit);
            const auto     diameter = glm::length(chart.high_ - chart.low_);
            if (!split.Build(edge, range, 5. * diameter / limit) || !valid || cursor != range.y ||
                error > limit) {
                return false;
            }
            if (!forward) {
                std::reverse(turns.begin() + first, turns.end());
                std::reverse(ring.begin() + first, ring.end());
            }
        }
        /*
         * Adjacent hulls must lie on opposite sides of their common vertex.
         */
        const bool closed = open.empty() || !open[i];
        if (ring.empty() || (closed && ring.size() < 3)) {
            return false;
        }
        if (!closed) {
            const auto [id, forward] = cycles[i].back();
            const auto poles         = edges[id].Controls();
            const auto p             = forward ? poles.back() : poles.front();
            ring.push_back(SheetPoint(chart, glm::dvec3(p) / p.w));
        }
        const auto joins = closed ? ring.size() : ring.size() - 2;
        for (std::size_t j = 0; j < joins; ++j) {
            const auto next = (j + 1) % ring.size();
            if (turns[j] == 0. && turns[next] == 0.) {
                continue;
            }
            const auto a = glm::normalize(ring[next] - ring[j]);
            const auto b = glm::normalize(ring[(next + 1) % ring.size()] - ring[next]);
            if (!(glm::length(a + b) > 2. * std::max(turns[j], turns[next]))) {
                return false;
            }
        }
        total += ring.size();
    }
    return true;
}
}

/**
 * @brief Tessellates each material face while keeping holes empty.
 * @param tolerance Maximum boundary deviation including float packing, in model units.
 * @return Indexed faces with unit-domain UV coordinates or a mesh error.
 */
RenderMesh PlanarSheet::Triangulate(double tolerance) const {
    if (!std::isfinite(tolerance) || !(tolerance > residual_)) {
        return {};
    }
    const auto reject = [](MeshStatus status) {
        RenderMesh empty;
        empty.status_ = status;
        return empty;
    };

    /*
     * Validate holes and islands together before filling the separate faces.
     */
    std::vector<Detail::PlaneLoops::Cycle> cycles;
    std::vector<unsigned>                  offsets;
    const auto                             ids = topology_.Edges().Ids();
    for (std::size_t i = 0; i < trims_.size(); ++i) {
        offsets.push_back(unsigned(cycles.size()));
        const auto loops = *topology_.FaceLoops(i);
        for (const auto& loop : loops) {
            auto& cycle = cycles.emplace_back();
            for (const auto& [index, forward] : std::get<0>(loop)) {
                cycle.emplace_back(ids[index], forward);
            }
        }
    }
    offsets.push_back(unsigned(cycles.size()));
    std::vector<std::vector<glm::dvec2>> rings;
    std::vector<unsigned>                parent;
    std::vector<double>                  areas;
    double                               error = 0.;
    const auto limit = std::min(.8 * (tolerance - residual_), chart_.scale_.x / 256.);
    if (!Detail::SheetBoundary(edges_, chart_, cycles, limit, rings, error)) {
        return reject(MeshStatus::BUDGET);
    }

    RenderMesh  mesh;
    const auto& plane  = chart_.frame_;
    const auto  normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
    mesh.origin_       = .5 * (chart_.low_ + chart_.high_);
    double packing     = 0.;
    for (unsigned face = 0; face < trims_.size(); ++face) {
        const auto first = offsets[face];
        const auto patch =
            TriangulatePlanar(std::span(rings).subspan(first, offsets[face + 1] - first));
        if (!patch) {
            return reject(MeshStatus::TOPOLOGY);
        }
        const auto base = unsigned(mesh.positions_.size());
        for (const auto p : patch.points_) {
            const auto local = (plane.origin_ - mesh.origin_) + p.x * plane.du_ + p.y * plane.dv_;
            mesh.positions_.emplace_back(local);
            mesh.normals_.emplace_back(normal);
            mesh.uvs_.emplace_back(p / chart_.scale_);
            packing = std::max(packing, glm::distance(local, glm::dvec3(mesh.positions_.back())));
        }
        for (auto tri : patch.triangles_) {
            tri += base;
            const glm::dvec3 a = mesh.positions_[tri.x], b = mesh.positions_[tri.y],
                             c = mesh.positions_[tri.z];
            if (!(glm::dot(glm::cross(b - a, c - a), normal) > 0.)) {
                return reject(MeshStatus::PRECISION);
            }
            mesh.triangles_.push_back(tri);
            mesh.triangle_faces_.push_back(face);
        }
    }
    mesh.deviation_ = error + residual_ + packing;
    if (mesh.deviation_ > tolerance) {
        return reject(MeshStatus::PRECISION);
    }
    if (!Detail::NestLoops(rings, 2. * mesh.deviation_, parent, areas)) {
        return reject(MeshStatus::TOPOLOGY);
    }
    for (unsigned f = 0; f < trims_.size(); ++f) {
        const auto first = offsets[f];
        if (areas[first] <= 0. || (parent[first] < areas.size() && areas[parent[first]] >= 0.)) {
            return reject(MeshStatus::TOPOLOGY);
        }
        for (auto j = first + 1; j < offsets[f + 1]; ++j) {
            if (parent[j] != first || areas[j] >= 0.) {
                return reject(MeshStatus::TOPOLOGY);
            }
        }
    }
    mesh.weld_.resize(mesh.positions_.size());
    std::iota(mesh.weld_.begin(), mesh.weld_.end(), 0u);
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
