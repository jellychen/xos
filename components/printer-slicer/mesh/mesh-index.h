/**
 * @file
 * @brief Provides a welded mesh and an interval index over its faces.
 */

#ifndef PRINTER_SLICER_MESH_MESH_INDEX_H
#define PRINTER_SLICER_MESH_MESH_INDEX_H

#include "../original-mesh.h"
#include "../slice-error.h"
#include "indexed-face.h"
#include "../stop-token.h"

#include <algorithm>
#include <span>
#include <vector>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Owns local-space positions, shared edges, and nonhorizontal faces in Z order.
 */
struct MeshIndex {
    /**
     * @brief Welded positions relative to the minimum referenced coordinates.
     */
    std::vector<glm::dvec3> vertices_;
    /**
     * @brief Unoriented vertex pairs, sorted within each edge.
     */
    std::vector<std::array<std::uint32_t, 2>> edges_;
    /**
     * @brief Nonhorizontal faces ordered by ascending minimum Z.
     */
    std::vector<IndexedFace> faces_;
    /**
     * @brief Maximum face end per subtree of the implicit interval tree.
     */
    std::vector<double> maximum_z_;
    /**
     * @brief Offset needed to restore input coordinates.
     */
    glm::dvec3 origin_{0.0};
    /**
     * @brief Referenced mesh extents in millimeters.
     */
    glm::dvec3 size_{0.0};
    /**
     * @brief Sorted unique local vertex heights.
     */
    std::vector<double> levels_;
    /**
     * @brief Elevated point minima and hanging ridge samples, sorted by local Z.
     */
    std::vector<glm::dvec3> tips_;
};

/**
 * @brief Validates the input and builds the canonical mesh representation.
 * @param view Input mesh.
 * @param stop Cooperative cancellation.
 * @param mesh Destination for the validated index.
 * @param contactPitch Spacing for independent mesh feature sampling, or zero to disable.
 * @param original Optional retained source mesh in input coordinates.
 * @return Failure information or NONE.
 * @throws std::bad_alloc If indexing storage cannot be allocated.
 */
[[nodiscard]] SliceError IndexMesh(
    const MeshView& view,
    StopToken       stop,
    MeshIndex&      mesh,
    double          contactPitch = 0.0,
    OriginalMesh*   original     = nullptr);

/**
 * @brief Visits triangles whose open Z interval overlaps the given query.
 * @param mesh Validated mesh index.
 * @param low Lowest query height in millimeters.
 * @param high Highest query height in millimeters, or low for a point query.
 * @param visit Callable receiving a const IndexedFace reference.
 * @param first First sorted face index in the subtree.
 * @param last One past the final face index.
 * @param node Subtree index in the maximum-end tree.
 */
template <typename Visitor>
void VisitFaces(
    const MeshIndex& mesh,
    double           low,
    double           high,
    const Visitor&   visit,
    std::size_t      first,
    std::size_t      last,
    std::size_t      node) {
    // Ordered starts and aggregated ends discard disjoint subtrees.
    if (first == last || mesh.faces_[first].low_ >= high || mesh.maximum_z_[node] <= low) {
        return;
    }
    if (last - first <= 8) {
        for (; first < last && mesh.faces_[first].low_ < high; ++first) {
            if (mesh.faces_[first].high_ > low) {
                visit(mesh.faces_[first]);
            }
        }
        return;
    }

    // Both children share the visitor and write to the same layer-local storage.
    const auto middle = first + (last - first) / 2;
    VisitFaces(mesh, low, high, visit, first, middle, node * 2);
    VisitFaces(mesh, low, high, visit, middle, last, node * 2 + 1);
}

/**
 * @brief Starts a Z interval query at the index root.
 * @param mesh Validated mesh index.
 * @param low Lowest query height in millimeters.
 * @param high Highest query height in millimeters, or low for a point query.
 * @param visit Callable receiving a const IndexedFace reference.
 */
template <typename Visitor>
void VisitFaces(const MeshIndex& mesh, double low, double high, const Visitor& visit) {
    VisitFaces(mesh, low, high, visit, 0, mesh.faces_.size(), 1);
}

}

#endif
