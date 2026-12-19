/**
 * @file surface-topology.h
 * @brief Audits live halfedges independently of the mesh circulators and cached counts.
 */

#ifndef TS_TEST_SURFACE_TOPOLOGY_H
#define TS_TEST_SURFACE_TOPOLOGY_H

#include "surface-sample.h"

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace XOS::TS::Test {

/**
 * @brief Checks directed edge uniqueness, complete vertex fans and all face and boundary loops.
 * @param mesh Mesh under test, which may contain tombstones before garbage collection.
 * @param boundaries Expected number of open contours or a negative value to infer it.
 * @param characteristic Expected Euler characteristic or a negative value to skip this check.
 * @param geometry Check coordinate validity and geometric degeneracy in geometry fixtures.
 * @throws std::runtime_error On invalid connectivity, non-finite positions or degenerate faces.
 */
inline void CheckTopology(
    const Surface::Mesh& mesh,
    int                  boundaries     = -1,
    int                  characteristic = -1,
    bool                 geometry       = true) {
    using namespace Surface;
    const auto vertices = mesh.VerticesSize(), halfedges = mesh.HalfedgesSize(),
               faces = mesh.FacesSize();
    RequireSurface(halfedges == 2 * mesh.EdgesSize(), "Halfedge storage is unpaired");

    /*
     * Derive incidence from the entire live edge set. A walk from just one outgoing
     * halfedge can miss a second closed fan attached to the same vertex.
     */
    std::vector<unsigned>        degree(vertices), open(vertices);
    std::unordered_set<uint64_t> directed;
    directed.reserve(mesh.HalfedgesCount());
    for (size_t i = 0; i < halfedges; ++i) {
        const Halfedge h(i);
        if (mesh.IsDeleted(h)) {
            continue;
        }
        const auto next = mesh.NextHalfedge(h), prev = mesh.PrevHalfedge(h),
                   twin = mesh.OppositeHalfedge(h);
        for (auto other : {next, prev, twin}) {
            RequireSurface(
                mesh.IsValid(other) && !mesh.IsDeleted(other),
                "Halfedge references a deleted slot");
        }
        RequireSurface(twin != h && mesh.OppositeHalfedge(twin) == h, "Broken opposite pair");
        RequireSurface(
            mesh.NextHalfedge(prev) == h && mesh.PrevHalfedge(next) == h, "Broken successor links");

        const auto from = mesh.FromVertex(h), to = mesh.ToVertex(h);
        RequireSurface(
            mesh.IsValid(from) && !mesh.IsDeleted(from) && mesh.IsValid(to) &&
                !mesh.IsDeleted(to) && from != to,
            "Invalid edge endpoints");
        if (geometry) {
            const auto& firstPoint = mesh.GetPosition(from);
            const auto& lastPoint  = mesh.GetPosition(to);
            RequireSurface(
                firstPoint[0] != lastPoint[0] || firstPoint[1] != lastPoint[1] ||
                    firstPoint[2] != lastPoint[2],
                "Collapsed geometric edge");
        }
        RequireSurface(mesh.FromVertex(next) == to, "Noncontiguous face boundary");
        RequireSurface(mesh.GetFace(next) == mesh.GetFace(h), "Successor leaves its face loop");
        RequireSurface(mesh.GetFace(twin) != mesh.GetFace(h), "Support edge or loose edge");
        const uint64_t key = (uint64_t(from.Index()) << 32) | to.Index();
        RequireSurface(directed.insert(key).second, "Duplicate directed edge");
        ++degree[from.Index()];
        open[from.Index()] += !mesh.GetFace(h).IsValid();
    }
    RequireSurface(directed.size() == mesh.HalfedgesCount(), "Incorrect live edge count");

    /*
     * A manifold fan is one permutation cycle. Stop after its independently counted
     * degree so that corrupt links fail deterministically instead of hanging a test.
     */
    size_t vertexCount = 0;
    for (size_t i = 0; i < vertices; ++i) {
        const Vertex v(i);
        if (mesh.IsDeleted(v)) {
            continue;
        }
        ++vertexCount;
        if (geometry) {
            const auto& p = mesh.GetPosition(v);
            RequireSurface(
                std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]),
                "Invalid vertex position");
        }
        RequireSurface(degree[i] > 0 && open[i] <= 1, "Isolated vertex or nonmanifold boundary");
        const auto first = mesh.GetHalfedge(v);
        RequireSurface(mesh.IsValid(first) && !mesh.IsDeleted(first), "Invalid outgoing halfedge");
        RequireSurface(
            !open[i] || !mesh.GetFace(first).IsValid(), "Boundary representative is interior");
        auto h = first;
        for (unsigned k = 0; k < degree[i]; ++k) {
            RequireSurface(
                mesh.FromVertex(h) == v && (!k || h != first), "Disconnected vertex fans");
            h = mesh.OppositeHalfedge(mesh.PrevHalfedge(h));
        }
        RequireSurface(h == first && mesh.IsManifold(v), "Nonmanifold vertex");
    }
    RequireSurface(vertexCount == mesh.VerticesCount(), "Incorrect live vertex count");

    /*
     * Each side must occur in exactly one face or rim. Cycle-specific stamps also
     * reject repeated vertices without a per-polygon allocation.
     */
    std::vector<unsigned char> seen(halfedges);
    std::vector<size_t>        stamp(vertices);
    size_t                     cycle = 0;
    auto                       visit = [&](Halfedge first, Face face) {
        ++cycle;
        auto       current = first;
        size_t     length  = 0;
        glm::dvec3 area(0);
        do {
            RequireSurface(
                mesh.IsValid(current) && !mesh.IsDeleted(current) && !seen[current.Index()] &&
                    mesh.GetFace(current) == face,
                "Overlapping or broken loop");
            seen[current.Index()] = 1;
            const auto v          = mesh.ToVertex(current);
            RequireSurface(stamp[v.Index()] != cycle, "Repeated vertex in one loop");
            stamp[v.Index()] = cycle;
            if (geometry) {
                const auto& a = mesh.GetPosition(mesh.FromVertex(current));
                const auto& b = mesh.GetPosition(v);
                area += glm::cross(glm::dvec3(a[0], a[1], a[2]), glm::dvec3(b[0], b[1], b[2]));
            }
            ++length;
            current = mesh.NextHalfedge(current);
        } while (current != first);
        RequireSurface(length >= 3, "Loop has fewer than three sides");
        if (geometry && face.IsValid()) {
            RequireSurface(glm::dot(area, area) > 0, "Collapsed polygon");
        }
    };
    for (size_t i = 0; i < faces; ++i) {
        const Face f(i);
        if (!mesh.IsDeleted(f)) {
            visit(mesh.GetHalfedge(f), f);
        }
    }
    RequireSurface(cycle == mesh.FacesCount(), "Incorrect live face count");
    const size_t faceCount = cycle;
    for (size_t i = 0; i < halfedges; ++i) {
        const Halfedge h(i);
        if (!mesh.IsDeleted(h) && !seen[i]) {
            visit(h, Face());
        }
    }
    if (boundaries >= 0) {
        RequireSurface(cycle - faceCount == size_t(boundaries), "Unexpected open contour count");
    }
    if (characteristic >= 0) {
        RequireSurface(
            vertexCount + faceCount == mesh.EdgesCount() + size_t(characteristic),
            "Euler characteristic changed");
    }
}

/**
 * @brief Audits only combinatorial manifoldness, including coincident intermediate positions.
 * @param mesh Active test surface after one history transition.
 * @param boundaries Expected number of boundary loops, if known.
 * @param characteristic Expected Euler characteristic, if known.
 */
inline void CheckManifold(const Surface::Mesh& mesh, int boundaries = -1, int characteristic = -1) {
    CheckTopology(mesh, boundaries, characteristic, false);
}

}

#endif
