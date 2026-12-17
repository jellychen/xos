/**
 * @file manifold-report.h
 * @brief Offending source elements of a triangle manifold audit.
 */

#ifndef TS_TRIS_MANIFOLD_REPORT_H
#define TS_TRIS_MANIFOLD_REPORT_H

#include <array>
#include <cstdint>
#include <vector>

namespace XOS::TS {

/**
 * @brief Owns diagnostic indices for an unchanged input triangle buffer.
 */
struct TrisManifoldReport {
    /**
     * @brief All triangles have valid, finite, distinct noncollinear positions.
     */
    bool valid_ = false;

    /**
     * @brief Invalid face rows and unreferenced original vertices.
     */
    std::vector<uint32_t> invalid_faces_, isolated_vertices_;

    /**
     * @brief Vertices with a disconnected link or a nonmanifold incident edge.
     */
    std::vector<uint32_t> non_manifold_vertices_;

    /**
     * @brief Sorted endpoint pairs with one incident triangle.
     */
    std::vector<std::array<uint32_t, 2>> boundary_edges_;

    /**
     * @brief Edges with over two incident faces, conflicting orientation or repeated facets.
     */
    std::vector<std::array<uint32_t, 2>> non_manifold_edges_;

    /**
     * @brief Checks the audit against an open or closed surface policy.
     * @param requireClosed Whether to disallow all boundaries.
     * @return True only if all incidence, vertex link and triangle checks passed.
     */
    [[nodiscard]] bool IsManifold(bool requireClosed = false) const noexcept {
        return valid_ && invalid_faces_.empty() && isolated_vertices_.empty() &&
               non_manifold_vertices_.empty() && non_manifold_edges_.empty() &&
               (!requireClosed || boundary_edges_.empty());
    }
};

}

#endif
