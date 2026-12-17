/**
 * @file contact-query.h
 * @brief Shared bounded inspection of polygon loops and triangle contacts.
 */

#ifndef TS_SURFACE_ALGORITHMS_CONTACT_QUERY_H
#define TS_SURFACE_ALGORITHMS_CONTACT_QUERY_H

#include "surface/mesh.h"
#include "base/math/spatial/aabb/bounds.h"

#include <array>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Retains original handles so a geometric touch is legal only at a shared feature.
 */
struct ContactTriangle {
    /**
     * @brief Three distinct vertices in the inspected surface.
     */
    std::array<Vertex, 3> vertices_;

    /**
     * @brief Owner of this triangle, used to distinguish real edges from diagonals.
     */
    Face owner_;

    /**
     * @brief Bit i marks a face boundary opposite corner i in the original polygon.
     */
    unsigned edges_;
};

/**
 * @brief Produces the same polygon decomposition for contact detection and reconstruction.
 * @param mesh Closed mesh with previously validated rings.
 * @param triangles Output source handles.
 * @param boxes Output bounds in the same order.
 * @return False when any polygon failed decomposition.
 */
[[nodiscard]] bool ContactGeometry(
    const Mesh&                           mesh,
    std::vector<ContactTriangle>&         triangles,
    std::vector<XOS::TS::Detail::Bounds>& boxes);

using FacePair = std::array<Face, 2>;

/**
 * @brief Reads a potentially damaged face cycle without using an unchecked circulator.
 * @param mesh Version containing the face.
 * @param face Live owner whose ring is requested.
 * @param ring Destination for incoming sides in traversal order.
 * @return False for invalid handles, a broken chain or a cycle not returning to its start.
 */
inline bool ReadRing(const Mesh& mesh, Face face, std::vector<Halfedge>& ring) {
    ring.clear();
    const auto first = mesh.GetHalfedge(face);
    auto       side  = first;
    do {
        if (!mesh.Available(side) || mesh.GetFace(side) != face ||
            !mesh.Available(mesh.ToVertex(side)) || ring.size() >= mesh.HalfedgesSize()) {
            return false;
        }
        ring.push_back(side);
        const auto next = mesh.NextHalfedge(side);
        if (!mesh.Available(next) || mesh.PrevHalfedge(next) != side) {
            return false;
        }
        side = next;
    } while (side != first);
    return true;
}

/**
 * @brief Scans candidate pairs once, optionally collecting source face handles per batch.
 * @param mesh Read-only version.
 * @param verified True only if a full topology audit has already validated the live rings.
 * @param pairs Optional output. Null enables early termination on the first contact.
 * @param unresolved Optional output for untriangulable faces. Null rejects the first such face.
 * @return False for an illegal contact or incomplete tessellation.
 */
[[nodiscard]] bool ScanContacts(
    const Mesh&            mesh,
    bool                   verified,
    std::vector<FacePair>* pairs,
    std::vector<Face>*     unresolved);

}

#endif
