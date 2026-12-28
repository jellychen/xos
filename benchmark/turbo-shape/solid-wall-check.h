/**
 * @file solid-wall-check.h
 * @brief Checks path and rotational sheet incidence, boundary links, winding and geometry.
 */

#ifndef TS_TEST_SOLID_WALL_CHECK_H
#define TS_TEST_SOLID_WALL_CHECK_H

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <source_location>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;
using UV    = glm::dvec2;
using Index = std::uint32_t;

/**
 * @brief Requires a condition even when assertions are disabled.
 * @param ok Expected result.
 * @param at Failure site.
 * @throws std::runtime_error When the result violates an invariant.
 */
void Check(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error(
            std::string(at.file_name()) + " line " + std::to_string(at.line()));
    }
}

/**
 * @brief Checks each vertex, each edge's endpoint order, and the two opposed oriented uses.
 * @tparam Sheet A set of connected parametric walls.
 * @param sheet Verified model.
 * @param closed Expected absence of free rims.
 */
template <class Sheet>
void CheckTopology(const Sheet& sheet, bool closed) {
    const auto& top   = sheet.Incidence();
    const auto  faces = sheet.Faces().size(), edges = top.Edges().Ids().size();
    Check(top.CheckStructure() && top.OpenFaceShells().empty() == closed);
    Check(faces && faces == top.Faces().Ids().size() && sheet.Sources().size() == faces);
    Check(!sheet.EdgeCurve(edges));
    if constexpr (requires { sheet.IsClosed(); }) {
        Check(sheet.IsClosed() == closed && !sheet.Support(faces) && !sheet.Reversed(faces));
    } else {
        Check(!sheet.PathSpan(faces));
    }
    Check(!sheet.VertexPoint(top.Vertices().Ids().size()));
    std::vector<bool> forward(faces);
    for (const auto& component : top.Shells()) {
        for (const auto& [id, natural] : std::get<0>(component).faces_) {
            forward[id] = natural;
        }
    }
    unsigned free = 0;
    for (Index e = 0; e < edges; ++e) {
        const auto curve = sheet.EdgeCurve(e).value();
        const auto range = curve.Space().Range();
        const auto ends  = top.EdgeVertices(e).value();
        Check(ends[0] != ends[1]);
        for (unsigned j = 0; j < 2; ++j) {
            const auto p = sheet.VertexPoint(ends[j]).value();
            Check(glm::distance(p, curve.Point(range[j]).value()) < 1.e-8);
        }
        auto uses = top.EdgeUses(e).value();
        Check(uses.size() == 1 || (uses.size() == 2 && uses[0].x != uses[1].x));
        free += uses.size() == 1;
        int direction = 0;
        for (const auto use : uses) {
            const auto& loop = std::get<0>(top.FaceLoops(use.x)->front());
            Check((loop.size() == 4 || loop.size() == 3) && loop[use.z].first == e);
            direction += forward[use.x] == loop[use.z].second ? 1 : -1;
        }
        Check(uses.size() == 1 || direction == 0);
    }
    Check((free == 0) == closed);
}

/**
 * @brief Encodes a directed welded edge as a collision-free key.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @return Packed vertex ids.
 */
std::uint64_t Key(Index a, Index b) {
    return (std::uint64_t(a) << 32) | b;
}

/**
 * @brief Validates every welded vertex link and measures the rendered geometry independently.
 * @tparam Sheet Wall type that exposes a triangulation.
 * @param sheet Surface patches to sample.
 * @param tolerance Combined chord and packing budget.
 * @param rims Expected count of simple boundary loops.
 * @return Total area and oriented volume.
 */
template <class Sheet>
UV Inspect(const Sheet& sheet, double tolerance, unsigned rims) {
    CheckTopology(sheet, !rims);
    const auto mesh = sheet.Triangulate(tolerance);
    const auto n    = mesh.positions_.size();
    Check(mesh && !mesh.triangles_.empty() && mesh.deviation_ <= tolerance);
    Check(n == mesh.weld_.size() && n == mesh.uvs_.size() && n == mesh.normals_.size());
    Check(mesh.triangle_faces_.size() == mesh.triangles_.size());
    std::unordered_map<std::uint64_t, Index> links;
    links.reserve(3 * mesh.triangles_.size());
    std::vector<Index> first(n, UINT32_MAX), degree(n), boundary(n, UINT32_MAX), incoming(n);
    UV                 measure(0.);
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto tri  = mesh.triangles_[i];
        const auto face = mesh.triangle_faces_[i];
        Check(face < sheet.Faces().size() && tri.x < n && tri.y < n && tri.z < n);
        const auto& chart = sheet.Faces()[face];
        const auto& space = chart.ControlNet()->basis_;
        const auto  u = space[0].Range(), v = space[1].Range();
        const Point a = mesh.positions_[tri.x], b = mesh.positions_[tri.y],
                    c     = mesh.positions_[tri.z];
        const auto normal = glm::cross(b - a, c - a);
        measure += UV(.5 * glm::length(normal), glm::dot(a, normal) / 6.);
        for (unsigned j = 0; j < 3; ++j) {
            const auto index = tri[j];
            const auto p = mesh.weld_[index], q = mesh.weld_[tri[(j + 1) % 3]],
                       r = mesh.weld_[tri[(j + 2) % 3]];
            Check(
                index >= p && p != q && mesh.weld_[p] == p &&
                mesh.positions_[index] == mesh.positions_[p]);
            Check(links.emplace(Key(p, q), r).second);
            ++degree[p];
            first[p]      = q;
            const auto uv = mesh.uvs_[index];
            const auto target =
                chart.Point(std::lerp(u.x, u.y, uv.x), std::lerp(v.x, v.y, uv.y)).value();
            Check(glm::distance(target, mesh.origin_ + Point(mesh.positions_[index])) <= tolerance);
            Check(std::abs(glm::length(mesh.normals_[index]) - 1.) < 1.e-5);
            Check(glm::dot(normal, Point(mesh.normals_[index])) > 0.);
        }
    }
    for (const auto& [key, third] : links) {
        const Index a = Index(key >> 32), b = Index(key);
        if (!links.contains(Key(b, a))) {
            Check(boundary[a] == UINT32_MAX && ++incoming[b] == 1);
            boundary[a] = first[a] = b;
        }
    }
    /*
     * At an interior vertex the successor walk must be a single cycle.
     * At a boundary vertex it must be one path from one free edge to the other.
     */
    for (Index i = 0; i < n; ++i) {
        if (!degree[i]) {
            continue;
        }
        const bool open = boundary[i] != UINT32_MAX;
        Check(bool(incoming[i]) == open);
        auto j = first[i];
        for (unsigned k = 0; k < degree[i]; ++k) {
            Check(!k || j != first[i]);
            j = links.at(Key(i, j));
        }
        Check(open ? !links.contains(Key(i, j)) : j == first[i]);
    }
    unsigned cycles = 0;
    for (Index i = 0; i < n; ++i) {
        if (boundary[i] == UINT32_MAX) {
            continue;
        }
        ++cycles;
        auto     j      = i;
        unsigned length = 0;
        do {
            const auto next = boundary[j];
            Check(next < n && ++length <= n);
            boundary[j] = UINT32_MAX;
            j           = next;
        } while (j != i);
        Check(length >= 3);
    }
    Check(cycles == rims);
    return measure;
}
}

#endif
