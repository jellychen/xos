/**
 * @file contact-index.h
 * @brief Retains an inspection's triangle hierarchy for queries on the same mesh version.
 */

#ifndef TS_SURFACE_ALGORITHMS_CONTACT_INDEX_H
#define TS_SURFACE_ALGORITHMS_CONTACT_INDEX_H

#include "contact-query.h"
#include "base/math/spatial/aabb/box-tree.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Owns immutable query data. Original vertex and face handles require the inspected version.
 */
struct ContactIndex {
    /**
     * @brief Immutable geometry retained only after a complete clean inspection.
     */
    std::shared_ptr<const Mesh> source_;

    /**
     * @brief Whether the inspected source had no open boundary.
     */
    bool closed_ = false;

    /**
     * @brief Minimum valid edge length used by the input's independent geometric audit.
     */
    double minimum_length_ = 0;

    /**
     * @brief Contiguous runs of triangles in original face order.
     */
    std::vector<ContactTriangle> triangles_;

    /**
     * @brief Model-space bounds, including when the contact pass used a projected axis.
     */
    XOS::TS::Detail::BoxTree tree_;

    /**
     * @brief Proves which faces have identical corner sequences and positions.
     * @param candidate Independently verified halfedge topology.
     * @return One byte per face slot in both versions, zero for deleted and modified faces.
     */
    [[nodiscard]] std::vector<unsigned char> Unchanged(const Mesh& candidate) const;

    /**
     * @brief Checks modified triangles against the retained part of the original surface.
     * @param candidate Inspected candidate geometry.
     * @param unchanged Mask produced by Unchanged on this candidate.
     * @param changed Complete tessellation of the other faces.
     * @param bounds Cartesian bounds in the same order as changed.
     * @param pairs Optional conflict destination. Null stops on the first invalid contact.
     * @return False on a detected contact when early termination was requested.
     */
    [[nodiscard]] bool CheckChanges(
        const Mesh&                              candidate,
        std::span<const unsigned char>           unchanged,
        std::span<const ContactTriangle>         changed,
        std::span<const XOS::TS::Detail::Bounds> bounds,
        std::vector<FacePair>*                   pairs) const;
};

}

#endif
