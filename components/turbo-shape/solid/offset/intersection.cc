/**
 * @file intersection.cc
 * @brief Solves vertex stars in local coordinates and joins open wall boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "intersection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Index = std::uint32_t;
using Point = glm::dvec3;

/**
 * @brief Finds the minimum displacement satisfying the entire vertex fan.
 * @param s Unchanged incidence.
 * @param planes Edited support frames.
 * @param normals Unit support normals.
 * @param start One outgoing half-edge.
 * @param out New vertex in model space.
 * @return True for a finite solution of the independent constraints.
 */
bool Corner(
    const Boundary&            s,
    std::span<const PlaneForm> planes,
    std::span<const Point>     normals,
    Index                      start,
    Point&                     out) noexcept {
    const auto           p = s.vertices_[s.uses_[start].vertex_];
    std::array<Point, 3> basis{};
    std::size_t          rank = 0;
    Point                shift{};
    auto                 i = start;

    /*
     * Orthogonalize at most three independent constraints. A split along a flat
     * wall has lower rank and keeps its free tangential coordinate.
     */
    do {
        const auto& use = s.uses_[i];
        const auto  f   = s.loops_[use.loop_].face_;
        const auto  n   = normals[f];
        auto        v   = n;
        for (std::size_t j = 0; j < rank; ++j) {
            v -= basis[j] * glm::dot(basis[j], v);
        }
        const double scale = glm::length(v);
        if (scale > 1e-12) {
            const auto axis = v / scale;
            basis[rank++]   = axis;
            shift += axis * ((glm::dot(n, planes[f].origin_ - p) - glm::dot(n, shift)) / scale);
        }
        i = s.uses_[use.twin_].next_;
    } while (i != start && rank < 3);
    out = p + shift;
    return std::isfinite(glm::length(out));
}

/**
 * @brief Collects one source face in shell order with optional reverse winding.
 * @param s Source incidence.
 * @param face Source face index.
 * @param map Layer vertex indices or an empty identity map.
 * @param reverse Reverse both exterior and interior rings.
 * @param plane Outward support on this layer.
 * @return One face ready for planar certification.
 */
PlanarFace CopyFace(
    const Boundary&        s,
    Index                  face,
    std::span<const Index> map,
    bool                   reverse,
    const PlaneForm&       plane) {
    PlanarFace result;
    result.plane_    = plane;
    result.reversed_ = reverse;
    const auto& f    = s.faces_[face];
    result.holes_.reserve(f.size_ - 1);
    for (Index j = 0; j < f.size_; ++j) {
        const auto& loop = s.loops_[f.first_ + j];
        auto&       ring = j ? result.holes_.emplace_back() : result.outer_;
        ring.reserve(loop.size_);
        for (Index k = 0; k < loop.size_; ++k) {
            const auto v = s.uses_[loop.first_ + k].vertex_;
            ring.push_back(map.empty() ? v : map[v]);
        }
        if (reverse) {
            std::reverse(ring.begin(), ring.end());
        }
    }
    return result;
}

/**
 * @brief Joins only the frontiers separating removed and retained faces.
 * @param s Original shell.
 * @param moved Vertex positions on offset planes.
 * @param planes Offset supports.
 * @param open Flags for removed faces.
 * @param inward Reverse the moved layer.
 * @return A single manifold wall or an invalid body.
 */
Body Wall(
    const Boundary&               s,
    std::span<const Point>        moved,
    std::span<const PlaneForm>    planes,
    std::span<const std::uint8_t> open,
    bool                          inward) {
    constexpr auto     missing = std::numeric_limits<Index>::max();
    std::vector<Index> outer(moved.size(), missing), inner(moved.size(), missing);
    std::vector<Point> vertices;
    vertices.reserve(2 * moved.size());
    std::vector<PlanarFace> faces;
    faces.reserve(2 * planes.size());
    for (const auto& use : s.uses_) {
        const auto v = use.vertex_;
        if (!open[s.loops_[use.loop_].face_] && outer[v] == missing) {
            outer[v] = Index(vertices.size());
            inner[v] = outer[v] + 1;
            vertices.push_back(inward ? s.vertices_[v] : moved[v]);
            vertices.push_back(inward ? moved[v] : s.vertices_[v]);
        }
    }
    for (Index i = 0; i < planes.size(); ++i) {
        if (!open[i]) {
            const auto& src = s.faces_[i].plane_;
            faces.push_back(CopyFace(s, i, outer, false, inward ? src : planes[i]));
            faces.push_back(CopyFace(s, i, inner, true, inward ? planes[i] : src));
            continue;
        }
        const auto& f = s.faces_[i];
        for (Index j = 0; j < f.size_; ++j) {
            const auto& ring = s.loops_[f.first_ + j];
            const auto  edge = [&](Index k) -> const EdgeUse& {
                return s.uses_[ring.first_ + k % ring.size_];
            };
            const auto gap = [&](Index k) {
                return open[s.loops_[s.uses_[edge(k).twin_].loop_].face_] != 0;
            };
            Index first = 0;
            while (first < ring.size_ && !gap(first)) {
                ++first;
            }

            /*
             * Keep an uninterrupted rim as one face with a hole. Adjacent
             * openings share no material along their common edge.
             */
            if (first == ring.size_) {
                auto& rim  = faces.emplace_back();
                rim.plane_ = planes[i];
                auto& hole = rim.holes_.emplace_back();
                rim.outer_.reserve(ring.size_);
                hole.reserve(ring.size_);
                for (Index k = 0; k < ring.size_; ++k) {
                    const auto v = s.uses_[ring.first_ + k].vertex_;
                    (j ? hole : rim.outer_).push_back(outer[v]);
                    (j ? rim.outer_ : hole).push_back(inner[v]);
                }
                auto& reversed = j ? rim.outer_ : hole;
                std::reverse(reversed.begin(), reversed.end());
                continue;
            }

            /*
             * Start at a missing edge so a retained run can cross the index
             * seam. Each run contributes a single polygon with two bridges
             * between layers and no artificial edges at interior corners.
             */
            const auto end = first + ring.size_;
            while (first < end) {
                if (gap(first)) {
                    ++first;
                    continue;
                }
                auto last = first + 1;
                while (last < end && !gap(last)) {
                    ++last;
                }
                auto& rim        = faces.emplace_back();
                rim.plane_       = planes[i];
                const auto count = last - first + 1;
                rim.outer_.resize(2 * count);
                for (Index k = 0; k < count; ++k) {
                    const auto v                  = edge(first + k).vertex_;
                    rim.outer_[k]                 = outer[v];
                    rim.outer_[2 * count - 1 - k] = inner[v];
                }
                first = last;
            }
        }
    }
    return Body::FromFaces(vertices, faces);
}

}

/**
 * @brief Intersects all changed planes at shared corners and optionally stitches an open wall.
 * @param body Source planar solid.
 * @param planes New oriented supports in original face order.
 * @param open Empty for a face edit or one flag per source face.
 * @param inward Use the moved shell as the inner layer.
 * @return A validated solid or an invalid candidate.
 */
Body RebuildPlanes(
    const Body&                   body,
    std::span<const PlaneForm>    planes,
    std::span<const std::uint8_t> open,
    bool                          inward) {
    const auto& s = body.Shell();
    if (!body || planes.size() != s.faces_.size() ||
        (!open.empty() && open.size() != planes.size())) {
        return {};
    }
    std::vector<Point> normals;
    normals.reserve(planes.size());
    for (const auto& plane : planes) {
        normals.push_back(glm::normalize(glm::cross(plane.du_, plane.dv_)));
    }
    std::vector<Point>        moved(s.vertices_.size());
    std::vector<std::uint8_t> done(moved.size());
    for (Index i = 0; i < s.uses_.size(); ++i) {
        const auto v = s.uses_[i].vertex_;
        if (!done[v]) {
            if (!Corner(s, planes, normals, i, moved[v])) {
                return {};
            }
            done[v] = 1;
        }
    }
    for (const auto edge : s.edges_) {
        const auto a = s.uses_[edge.x].vertex_, b = s.uses_[edge.y].vertex_;
        if (!(glm::dot(moved[b] - moved[a], s.vertices_[b] - s.vertices_[a]) > 0.)) {
            return {};
        }
    }

    /*
     * Face projection checks residuals on every incident plane, including
     * redundant constraints. Certify even the removed faces before stitching.
     */
    std::vector<PlanarFace> faces;
    faces.reserve(planes.size());
    for (Index i = 0; i < planes.size(); ++i) {
        faces.push_back(CopyFace(s, i, {}, false, planes[i]));
    }
    auto candidate = Body::FromFaces(moved, faces);
    if (!candidate || open.empty()) {
        return candidate;
    }
    return Wall(s, moved, planes, open, inward);
}

}
