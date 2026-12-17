/**
 * @file surface-state.h
 * @brief Serializes logical mesh state independently of allocator addresses and object padding.
 */

#ifndef TS_TEST_SURFACE_STATE_H
#define TS_TEST_SURFACE_STATE_H

#include "surface-sample.h"

#include <array>
#include <bit>
#include <string>
#include <vector>

namespace XOS::TS::Test {

/**
 * @brief Produces a reproducible fingerprint for comparisons between independent executables.
 * @param state Ordered coordinate bits, property values and connectivity.
 * @return Digest for diagnostics. In-process rollback comparisons use all words directly.
 */
inline uint64_t SurfaceDigest(const std::vector<uint32_t>& state) {
    uint64_t digest = 14695981039346656037ull;
    for (auto word : state) {
        digest = (digest ^ word) * 1099511628211ull;
    }
    return digest;
}

/**
 * @brief Seeds one independently checkable property per element kind.
 * @param mesh Surface receiving four test columns.
 * @param seed Fixture-specific prefix used to distinguish different versions.
 */
inline void LabelSurface(Surface::Mesh& mesh, uint32_t seed) {
    auto vertices = mesh.AddVertexProperty<uint32_t>("v:sample", 0);
    auto edges    = mesh.AddEdgeProperty<uint32_t>("e:sample", 0);
    auto sides    = mesh.AddHalfedgeProperty<uint32_t>("h:sample", 0);
    auto faces    = mesh.AddFaceProperty<uint32_t>("f:sample", 0);
    auto label    = [seed](auto& property, const auto& elements) {
        for (auto element : elements) {
            property.Set(element, (seed + 1) * 65537u + element.Index());
        }
    };
    label(vertices, mesh.Vertices());
    label(edges, mesh.Edges());
    label(sides, mesh.Halfedges());
    label(faces, mesh.Faces());
}

/**
 * @brief Captures typed property values, slot order, tombstones, connectivity and position bits.
 * @param mesh Read-only mesh, including deleted slots awaiting garbage collection.
 * @return Independent words for exact comparison before and after a rollback.
 */
inline std::vector<uint32_t> SurfaceState(const Surface::Mesh& mesh) {
    using namespace Surface;
    const auto vertices = mesh.GetVertexProperty<uint32_t>("v:sample");
    const auto edges    = mesh.GetEdgeProperty<uint32_t>("e:sample");
    const auto sides    = mesh.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto faces    = mesh.GetFaceProperty<uint32_t>("f:sample");
    RequireSurface(vertices && edges && sides && faces, "Missing property after an edit");

    /*
     * Include deleted elements. Skipping them would conceal changes to the values
     * subsequently reused by a recycler or restored by a branch of the history.
     */
    std::vector<uint32_t> state;
    state.reserve(
        128 + 6 * mesh.VerticesSize() + 6 * mesh.HalfedgesSize() + 2 * mesh.EdgesSize() +
        3 * mesh.FacesSize());
    auto put   = [&](auto word) { state.push_back(static_cast<uint32_t>(word)); };
    auto names = [&](const auto& columns) {
        put(columns.size());
        for (const auto& name : columns) {
            put(name.size());
            for (unsigned char c : name) {
                put(c);
            }
        }
    };
    put(mesh.VerticesSize());
    put(mesh.VerticesCount());
    put(mesh.HalfedgesSize());
    put(mesh.HalfedgesCount());
    put(mesh.EdgesSize());
    put(mesh.EdgesCount());
    put(mesh.FacesSize());
    put(mesh.FacesCount());
    names(mesh.VertexProperties());
    names(mesh.HalfedgeProperties());
    names(mesh.EdgeProperties());
    names(mesh.FaceProperties());

    for (size_t i = 0; i < mesh.VerticesSize(); ++i) {
        const Vertex v(i);
        put(mesh.IsDeleted(v));
        put(mesh.GetHalfedge(v).Index());
        put(vertices[v]);
        const auto& point = mesh.GetPosition(v);
        for (int axis = 0; axis < 3; ++axis) {
            const auto bytes =
                std::bit_cast<std::array<uint32_t, sizeof(Scalar) / sizeof(uint32_t)>>(point[axis]);
            for (auto word : bytes) {
                put(word);
            }
        }
    }

    for (size_t i = 0; i < mesh.HalfedgesSize(); ++i) {
        const Halfedge h(i);
        put(mesh.IsDeleted(h));
        put(mesh.ToVertex(h).Index());
        put(mesh.GetFace(h).Index());
        put(mesh.NextHalfedge(h).Index());
        put(mesh.PrevHalfedge(h).Index());
        put(sides[h]);
    }

    for (size_t i = 0; i < mesh.EdgesSize(); ++i) {
        const Edge e(i);
        put(mesh.IsDeleted(e));
        put(edges[e]);
    }

    for (size_t i = 0; i < mesh.FacesSize(); ++i) {
        const Face f(i);
        put(mesh.IsDeleted(f));
        put(mesh.GetHalfedge(f).Index());
        put(faces[f]);
    }
    return state;
}

}

#endif
