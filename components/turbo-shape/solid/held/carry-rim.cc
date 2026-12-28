/**
 * @file carry-rim.cc
 * @brief Restricts the extended bevel of a straight pocket or circular bore to its rim.
 * @details Adapted from SolidCraft fill_past_rim and chamfer_side. See solid/NOTICE.
 */

#include "carry-rim.h"

#include "solid/blend/section.h"
#include "solid/boolean/boolean.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;
using Index = unsigned;

/**
 * @brief Marks a missing reference during loop and vertex remapping.
 */
constexpr Index kNone = std::numeric_limits<Index>::max();

/**
 * @brief Maximum direction cosine between the floor normal and a straight wall normal.
 */
constexpr double kSquare = 1.e-9;

/**
 * @brief Computes the outward normal of a verified planar seat.
 * @param shell Source boundary.
 * @param face Index of a planar face.
 * @return Unit normal in world coordinates.
 */
[[nodiscard]] Point Normal(const Boundary& shell, Index face) {
    const auto& p = shell.faces_[face].plane_;
    return glm::normalize(glm::cross(p.du_, p.dv_));
}

/**
 * @brief Rebuilds unchanged planar loops with compacted indices, optionally filling one circular
 * hole.
 * @param body Source stock.
 * @param vertices Source positions after any planar rail displacements.
 * @param skip Faces removed with a circular blind pocket.
 * @param hole Interior loop to remove from the planar outer seat.
 * @return Checked single shell retaining all remaining planar faces.
 */
[[nodiscard]] Body PlanarPart(
    const Body&            body,
    std::span<const Point> vertices,
    std::span<const Index> skip = {},
    Index                  hole = kNone) {
    const auto&             shell = body.Shell();
    std::vector<Index>      ids(vertices.size(), kNone);
    std::vector<Point>      points;
    std::vector<PlanarFace> faces;
    points.reserve(vertices.size());
    faces.reserve(shell.faces_.size());
    for (Index i = 0; i < shell.faces_.size(); ++i) {
        if (std::ranges::find(skip, i) != skip.end()) {
            continue;
        }
        if (shell.geometry_ && !std::get_if<PlaneForm>(shell.geometry_->surfaces_[i].Form())) {
            return {};
        }
        auto&       out  = faces.emplace_back();
        const auto& face = shell.faces_[i];
        for (Index j = 0; j < face.size_; ++j) {
            const auto loop = face.first_ + j;
            if (loop == hole) {
                if (!j) {
                    return {};
                }
                continue;
            }
            auto& ring = j ? out.holes_.emplace_back() : out.outer_;
            for (const auto& use : body.LoopEdges(loop)) {
                if (shell.geometry_ && shell.geometry_->curves_[use.edge_]) {
                    return {};
                }
                auto& id = ids[use.vertex_];
                if (id == kNone) {
                    id = Index(points.size());
                    points.push_back(vertices[use.vertex_]);
                }
                ring.push_back(id);
            }
        }
    }
    return Body::FromFaces(points, faces);
}

/**
 * @brief Handles a complete circular pocket by revolving its clipped straight section.
 * @param body Original stock.
 * @param floor Candidate disk at the bottom of the pocket.
 * @param law Setback convention relative to the original faces.
 * @return Stock rebuilt with an exact conical wall, absent for incomplete or non-axial seats.
 */
[[nodiscard]] Body Circular(const Body& body, Index floor, EdgeBlend law) {
    const auto& shell = body.Shell();
    const auto& geo   = *shell.geometry_;
    const auto  ring  = body.FaceEdges(floor);
    if (ring.size() != 2 || !std::get_if<PlaneForm>(geo.surfaces_[floor].Form())) {
        return {};
    }
    const auto           normal = Normal(shell, floor);
    std::array<Index, 3> removed{floor, kNone, kNone};
    const AxialForm*     base    = nullptr;
    Index                opening = kNone;
    for (Index i = 0; i < 2; ++i) {
        const auto& side = shell.uses_[ring[i].twin_];
        const Index wall = shell.loops_[side.loop_].face_;
        const auto* axis = geo.surfaces_[wall].CylinderSupport();
        if (!axis || !geo.reversed_[wall] || body.FaceEdges(wall).size() != 4 ||
            glm::dot(axis->z_, normal) < 1. - kSquare || !geo.curves_[side.edge_]) {
            return {};
        }
        if (base && (axis->origin_ != base->origin_ || axis->z_ != base->z_ ||
                     axis->height_ != base->height_ || axis->radius_ != base->radius_)) {
            return {};
        }
        base             = axis;
        removed[i + 1]   = wall;
        const auto& far  = shell.uses_[shell.uses_[side.next_].next_];
        const Index loop = shell.uses_[far.twin_].loop_;
        const Index roof = shell.loops_[loop].face_;
        if ((i && opening != loop) || shell.loops_[loop].size_ != 2 ||
            !std::get_if<PlaneForm>(geo.surfaces_[roof].Form()) ||
            glm::dot(Normal(shell, roof), normal) < 1. - kSquare) {
            return {};
        }
        opening = loop;
    }

    /* The axial rise on either side is unambiguous when the entire wall leans
       less along world Z than the floor normal does. */
    if (removed[1] == removed[2] ||
        (law.kind_ != BlendKind::CHAMFER && std::abs(normal.z) <= std::sqrt(.5) + kSquare)) {
        return {};
    }
    const auto section = Setbacks(law, 0., normal.z > 0.);
    if (!(section.x > 0. && section.x < base->radius_ && section.y >= base->height_)) {
        return {};
    }

    const Body   filled = PlanarPart(body, shell.vertices_, removed, opening);
    const double volume = std::numbers::pi * base->radius_ * base->radius_ * base->height_;
    if (!filled ||
        std::abs((filled.Volume() - body.Volume()) - volume) > kSquare * filled.Volume()) {
        return {};
    }
    const double    start = base->radius_ - section.x;
    const double    end   = start + section.x * (base->height_ / section.y);
    const PlaneForm plane{base->origin_, base->x_, glm::cross(base->z_, base->x_)};
    const auto      pocket = Frustum(start, end, base->height_, plane);
    if (!pocket || WorkScope::Cancelled()) {
        return {};
    }
    auto cut = Boolean(filled, pocket, BoolOp::CUT);
    if (!cut || cut->size() != 1) {
        return {};
    }
    return std::move(cut->front());
}

/**
 * @brief Clips straight bevel planes between one convex floor loop and a parallel outer plane.
 * @param body Immutable original stock.
 * @param floor Common face under the selected walls.
 * @param selected Mask of picked source edges.
 * @param law Setback convention.
 * @return Rebuilt solid if the rails preserve the order of all floor and rim vertices.
 */
[[nodiscard]] Body
Straight(const Body& body, Index floor, std::span<const unsigned char> selected, EdgeBlend law) {
    const auto&             shell = body.Shell();
    const auto              ring  = body.FaceEdges(floor);
    const auto              n     = Normal(shell, floor);
    const auto              count = ring.size();
    std::vector<Index>      top(count);
    std::vector<Point>      walls(count);
    std::vector<glm::dvec2> offsets(count, glm::dvec2(0.));
    Index                   opening = kNone;
    double                  height  = 0.;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& mate = shell.uses_[ring[i].twin_];
        const Index wall = shell.loops_[mate.loop_].face_;
        const auto& far  = shell.uses_[shell.uses_[mate.next_].next_];
        const Index loop = shell.uses_[far.twin_].loop_;
        const auto  roof = shell.loops_[loop].face_;
        if (body.FaceEdges(wall).size() != 4 || shell.loops_[loop].size_ != count ||
            shell.faces_[roof].first_ == loop || (i && opening != loop) ||
            glm::dot(Normal(shell, roof), n) < 1. - kSquare) {
            return {};
        }
        opening           = loop;
        const auto origin = shell.vertices_[ring[i].vertex_];
        const auto along  = glm::normalize(shell.vertices_[mate.vertex_] - origin);
        walls[i]          = Normal(shell, wall);
        top[i]            = far.vertex_;
        const auto delta  = shell.vertices_[top[i]] - origin;
        if (!i) {
            height = glm::dot(delta, n);
        }
        if (!(height > 0.) || glm::length(delta - height * n) > kSquare * std::max(height, 1.) ||
            glm::length(glm::cross(n, along) - walls[i]) > kSquare) {
            return {};
        }
        if (!selected[ring[i].edge_]) {
            continue;
        }
        if (law.kind_ != BlendKind::CHAMFER && std::abs(n.z - walls[i].z) <= kSquare) {
            return {};
        }
        const auto section = Setbacks(law, 0., n.z > walls[i].z);
        if (!(section.x > 0. && section.y >= height)) {
            return {};
        }
        offsets[i] = {section.x, section.x * (1. - height / section.y)};
    }

    /* Each pair of adjacent bevel planes defines one mitre. Intersect their
       traces at the floor and the rim before changing any source vertex. */
    auto points = shell.vertices_;
    for (std::size_t i = 0; i < count; ++i) {
        const auto   prev = i ? i - 1 : count - 1;
        const Point  a = walls[prev], b = walls[i];
        const double sine = glm::dot(n, glm::cross(a, b));
        if (!(sine > kSquare)) {
            return {};
        }
        for (int end = 0; end < 2; ++end) {
            const Point direction = offsets[i][end] * a - offsets[prev][end] * b;
            points[end ? top[i] : ring[i].vertex_] += glm::cross(n, direction) / sine;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto j     = (i + 1) % count;
        const auto along = glm::cross(walls[i], n);
        if (!(glm::dot(points[ring[j].vertex_] - points[ring[i].vertex_], along) > 0. &&
              glm::dot(points[top[j]] - points[top[i]], along) > 0.)) {
            return {};
        }
    }
    return RebuildRim(body, points);
}

}

Body RebuildRim(const Body& body, std::span<const Point> points) {
    if (body.Shell().geometry_ || points.size() != body.Shell().vertices_.size() ||
        WorkScope::Cancelled()) {
        return {};
    }
    return PlanarPart(body, points);
}

Body FillPastRim(const Body& body, std::span<const Point> picks, EdgeBlend law) {
    const auto bounds = body.Bounds();
    if (!bounds || picks.empty() || WorkScope::Cancelled()) {
        return {};
    }
    const auto&                shell = body.Shell();
    const double               reach = .05 * glm::length(bounds->second - bounds->first) + 1.e-3;
    std::vector<unsigned char> selected(shell.edges_.size());
    std::size_t                count = 0;
    glm::uvec2                 faces{};
    for (auto p : picks) {
        const auto hit = NearestEdge(body, p);
        if (!hit || hit->distance_ > reach || WorkScope::Cancelled()) {
            return {};
        }
        if (!count) {
            const auto pair = body.EdgeFaces(hit->edge_);
            if (!pair) {
                return {};
            }
            faces = *pair;
        }
        if (!selected[hit->edge_]) {
            selected[hit->edge_] = 1;
            ++count;
        }
    }
    for (Index floor : {faces.x, faces.y}) {
        const auto ring = body.FaceEdges(floor);
        const auto picked =
            std::ranges::count_if(ring, [&](const EdgeUse& u) { return selected[u.edge_] != 0; });
        if (shell.faces_[floor].size_ != 1 || std::size_t(picked) != count) {
            continue;
        }
        auto candidate =
            shell.geometry_ ? Circular(body, floor, law) : Straight(body, floor, selected, law);
        if (candidate) {
            return candidate;
        }
    }
    return {};
}

}
