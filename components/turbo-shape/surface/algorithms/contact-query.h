/**
 * @file contact-query.h
 * @brief Shared bounded inspection of polygon loops and triangle contacts.
 */

#ifndef TS_SURFACE_ALGORITHMS_CONTACT_QUERY_H
#define TS_SURFACE_ALGORITHMS_CONTACT_QUERY_H

#include "surface/mesh.h"
#include "base/math/spatial/aabb/bounds.h"

#include <array>
#include <span>
#include <cstdint>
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

/**
 * @brief Constructs the prospective triangulation of the polygons touched by an edit.
 * @param mesh Source of live face and vertex handles.
 * @param faces Affected face handles, each exactly once.
 * @param moved One byte per vertex slot identifying the moving vertices.
 * @param targets Requested positions. Leave both spans empty for the current coordinates.
 * @param triangles Appended triangle connectivity.
 * @param boxes Appended bounds in triangle order.
 * @return True if every requested face can be tessellated.
 */
[[nodiscard]] bool ContactPatch(
    const Mesh&                           mesh,
    std::span<const Face>                 faces,
    std::span<const uint8_t>              moved,
    std::span<const Point>                targets,
    std::vector<ContactTriangle>&         triangles,
    std::vector<XOS::TS::Detail::Bounds>& boxes);

/**
 * @brief Reuses a checked topology while auditing all changed face geometry and contacts.
 * @param verified Immutable input that passed IsManifoldSurface before the edit.
 * @param candidate Private position edit with unchanged connectivity.
 * @return True after checking contacts and rechecking topology if any links changed.
 */
[[nodiscard]] bool ValidPositionUpdate(const Mesh& verified, const Mesh& candidate);

struct ContactIndex;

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
 * @param index Optional output of Cartesian bounds and handles for a successful query.
 * @param previous Optional certified source for an edit. Unchanged pairs retain their verdict.
 * @return False for an illegal contact or incomplete tessellation.
 */
[[nodiscard]] bool ScanContacts(
    const Mesh&            mesh,
    bool                   verified,
    std::vector<FacePair>* pairs,
    std::vector<Face>*     unresolved,
    ContactIndex*          index    = nullptr,
    const ContactIndex*    previous = nullptr);

}

#endif
