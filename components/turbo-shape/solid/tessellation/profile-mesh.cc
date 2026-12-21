/**
 * @file profile-mesh.cc
 * @brief Zips angular samples to a circular base without cutting across vertical steps.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "profile-mesh.h"

#include "chord.h"
#include "solid/topo/wall-trim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point    = glm::dvec3;
using Controls = std::span<const glm::dvec4>;

/**
 * @brief Bounds the curve-to-chord deviation by the farthest Cartesian control.
 * @param row Positive Bezier controls, at most degree sixteen.
 * @param edge Receives the start of each accepted interval after the first.
 * @param seams Canonical positions.
 * @param options Chord and storage limits.
 * @param depth Remaining subdivisions.
 * @param first True when the start is already a topological vertex.
 * @param split Retain an interior point even when an arc and its closing chord fit the tolerance.
 * @return False on resource exhaustion or unresolved curvature.
 */
bool Divide(
    Controls                   row,
    std::vector<unsigned>&     edge,
    Seams&                     seams,
    const TessellationOptions& options,
    unsigned                   depth,
    bool                       first,
    bool                       split = false) {
    const auto a       = Point(row.front()) / row.front().w;
    const auto b       = Point(row.back()) / row.back().w;
    const auto d       = b - a;
    const auto length2 = glm::dot(d, d);
    if (!(length2 > 0.) || row.size() > 17 || edge.size() >= 65536 ||
        seams.points_.size() >= options.max_triangles_) {
        return false;
    }
    double worst = 0.;
    for (const auto p : row.subspan(1, row.size() - 2)) {
        const auto v         = Point(p) / p.w - a;
        const auto deviation = v - std::clamp(glm::dot(v, d) / length2, 0., 1.) * d;
        worst                = std::max(worst, glm::dot(deviation, deviation));
    }
    if (!split && worst <= .81 * options.tolerance_ * options.tolerance_) {
        if (!first) {
            edge.push_back(unsigned(seams.points_.size()));
            seams.points_.push_back(a);
        }
        seams.deviation_ = std::max(seams.deviation_, std::sqrt(worst));
        return true;
    }
    if (!depth) {
        return false;
    }
    std::array<glm::dvec4, 17> left, right;
    std::ranges::copy(row, right.begin());
    for (std::size_t i = 0; i < row.size(); ++i) {
        left[i] = right[0];
        for (std::size_t j = 1; j < row.size() - i; ++j) {
            right[j - 1] = .5 * (right[j - 1] + right[j]);
        }
    }
    return Divide(Controls(left).first(row.size()), edge, seams, options, depth - 1, first) &&
           Divide(Controls(right).first(row.size()), edge, seams, options, depth - 1, false);
}

}

/**
 * @brief Samples interior knots once and recurses only on curved intervals.
 * @param curve Exact spatial contour.
 * @param edge Canonical indices in native order.
 * @param seams Shared station table.
 * @param options Precision and triangle limits.
 * @return True for all resolved spans.
 */
bool TraceProfile(
    const Curve&               curve,
    std::vector<unsigned>&     edge,
    Seams&                     seams,
    const TessellationOptions& options) {
    const auto pieces = curve.BezierPieces();
    bool       first  = true;
    for (const auto& piece : pieces) {
        if (!Divide(piece.Controls(), edge, seams, options, 32, first, pieces.size() == 1)) {
            return false;
        }
        first = false;
    }
    return !first;
}

/**
 * @brief Assigns every angular segment to its own opposing half-step on the base circle.
 * @details A rise uses the next station, a fall the preceding one. This keeps the
 * signed area positive even where many samples occupy the same longitude.
 * @param shell Verified oriented shell.
 * @param face Wall chart.
 * @param seams Shared boundary samples with the flat rim still unsampled.
 * @param options Model-space chord budget.
 * @param mesh Receives the profiled wall before the cap consumes its base samples.
 * @return Mesh status for the whole strip.
 */
MeshStatus MeshProfile(
    const Boundary&            shell,
    unsigned                   face,
    Seams&                     seams,
    const TessellationOptions& options,
    RenderMesh&                mesh) {
    const auto& g    = *shell.geometry_;
    const auto& wall = std::get<AxialForm>(*g.surfaces_[face].Form());
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    const auto  last = loop.first_ + loop.size_;
    unsigned    base = loop.first_;
    while (base < last && g.sides_[base] != kProfileBase) {
        ++base;
    }
    if (base == last) {
        return MeshStatus::TOPOLOGY;
    }
    const auto e   = shell.uses_[base].edge_;
    auto&      rim = seams.edges_[e];
    if (rim.size() != 2) {
        return MeshStatus::TOPOLOGY;
    }

    std::vector<unsigned> contour{shell.uses_[base].vertex_};
    std::vector<unsigned> owners;
    const auto            left    = shell.uses_[base].uv_.x;
    const auto            right   = shell.uses_[shell.uses_[base].next_].uv_.x;
    const auto            sign    = g.reversed_[face] ? -1. : 1.;
    const auto            offset  = unsigned(mesh.positions_.size());
    const auto            tangent = glm::cross(wall.z_, wall.x_);
    double                error   = seams.deviation_;
    rim.resize(1);
    rim.front() = contour.front();
    for (auto i = base;;) {
        i = i == loop.first_ ? last - 1 : i - 1;
        if (i == base) {
            break;
        }
        const auto  edge      = shell.uses_[i].edge_;
        const auto& samples   = seams.edges_[edge];
        const bool  backwards = shell.edges_[edge].x == i;
        const bool  vertical  = g.sides_[i] == kProfileRise;
        for (std::size_t j = 1; j < samples.size(); ++j) {
            if (mesh.triangles_.size() + contour.size() + rim.size() > options.max_triangles_) {
                return MeshStatus::BUDGET;
            }
            const auto id = samples[backwards ? samples.size() - 1 - j : j];
            const auto a = seams.points_[contour.back()], b = seams.points_[id];
            if (vertical) {
                owners.push_back(unsigned(rim.size()) - (glm::dot(b - a, wall.z_) < 0. ? 1u : 0u));
            } else {
                const auto u = WallUV(wall, a, kProfileArc).x, v = WallUV(wall, b, kProfileArc).x;
                if (!(sign * (v - u) > 0.)) {
                    return MeshStatus::TOPOLOGY;
                }
                error             = std::max(error, Sag(wall.radius_, v - u));
                const auto mid    = .5 * (u + v);
                const auto radial = std::cos(mid) * wall.x_ + std::sin(mid) * tangent;
                owners.push_back(unsigned(rim.size()));
                rim.push_back(unsigned(seams.points_.size()));
                seams.points_.push_back(wall.origin_ + wall.radius_ * radial);
            }
            contour.push_back(id);
        }
    }
    if (rim.size() < 2 || owners.empty() || owners.front() != 1 ||
        owners.back() + 1 != rim.size()) {
        return MeshStatus::TOPOLOGY;
    }
    double     packing = 0.;
    const auto emit    = [&](unsigned id) {
        const auto p     = seams.points_[id];
        const auto uv    = WallUV(wall, p, kProfileArc);
        const auto local = p - options.origin_;
        mesh.positions_.emplace_back(local);
        mesh.weld_.push_back(id);
        mesh.uvs_.emplace_back((uv.x - left) / (right - left), uv.y / wall.height_);
        mesh.normals_.emplace_back(sign * (std::cos(uv.x) * wall.x_ + std::sin(uv.x) * tangent));
        packing = std::max(packing, glm::distance(local, Point(mesh.positions_.back())));
    };
    for (const auto id : contour) {
        emit(id);
    }
    for (std::size_t j = 1; j < rim.size(); ++j) {
        emit(rim[j]);
    }
    mesh.deviation_    = std::max(mesh.deviation_, g.gap_ + error + packing);
    const auto station = [&](unsigned k) { return offset + unsigned(contour.size()) - 1 + k; };
    for (unsigned j = 0; j < owners.size(); ++j) {
        if (j && owners[j] != owners[j - 1]) {
            if (owners[j] != owners[j - 1] + 1) {
                return MeshStatus::TOPOLOGY;
            }
            mesh.triangles_.emplace_back(station(owners[j - 1]), station(owners[j]), offset + j);
            mesh.triangle_faces_.push_back(face);
        }
        mesh.triangles_.emplace_back(offset + j, station(owners[j]), offset + j + 1);
        mesh.triangle_faces_.push_back(face);
    }
    rim.push_back(contour.back());
    if (shell.edges_[e].x != base) {
        std::ranges::reverse(rim);
    }
    return MeshStatus::SUCCESS;
}

}
