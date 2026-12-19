/**
 * @file face-ring.h
 * @brief Walks a selected face with bounded, reciprocal halfedge traversal.
 */

#ifndef TS_SURFACE_ALGORITHMS_FACE_RING_H
#define TS_SURFACE_ALGORITHMS_FACE_RING_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Visits a local ring in the same order as Mesh::Halfedges.
 * @tparam Visit Predicate taking a halfedge and returning a boolean.
 * @param mesh Manifold input, borrowed for the duration of the walk.
 * @param face Selected face, possibly stale.
 * @param visit Predicate called once per side. It must not modify the mesh.
 * @return False for a broken ring, fewer than three corners or a rejected side.
 */
template <class Visit>
[[nodiscard]] bool VisitFaceRing(const Mesh& mesh, Face face, const Visit& visit) {
    if (!mesh.Available(face)) {
        return false;
    }

    const auto first  = mesh.GetHalfedge(face);
    auto       side   = first;
    size_t     degree = 0;
    do {
        if (!mesh.Available(side) || mesh.GetFace(side) != face ||
            ++degree > mesh.HalfedgesSize()) {
            return false;
        }
        const auto next = mesh.NextHalfedge(side);
        if (!mesh.Available(next) || mesh.PrevHalfedge(next) != side ||
            !mesh.Available(mesh.FromVertex(side)) || !mesh.Available(mesh.ToVertex(side)) ||
            mesh.FromVertex(next) != mesh.ToVertex(side) || !visit(side)) {
            return false;
        }
        side = next;
    } while (side != first);
    return degree >= 3;
}

}

#endif
