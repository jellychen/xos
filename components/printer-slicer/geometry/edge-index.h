/**
 * @file
 * @brief Declares the boundary hierarchy used for planar clipping.
 */

#ifndef PRINTER_SLICER_GEOMETRY_EDGE_INDEX_H
#define PRINTER_SLICER_GEOMETRY_EDGE_INDEX_H

#include "../layer.h"
#include "../slice-error.h"
#include "edge.h"

#include <array>
#include <limits>
#include <stop_token>
#include <vector>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Identifies a bounding box by its minimum and maximum corners.
 */
using Bounds = std::array<glm::dvec2, 2>;

/**
 * @brief Holds one layer's edges and the bounding boxes of a median partition.
 */
struct EdgeIndex {
    /**
     * @brief Boundary edges, oriented with material on their left.
     */
    std::vector<Edge> edges_;
    /**
     * @brief Axis-aligned bounding boxes for implicit tree nodes.
     */
    std::vector<Bounds> boxes_;
    /**
     * @brief Solid section area in square millimeters after subtracting holes.
     */
    double material_area_ = 0.0;
};

/**
 * @brief Computes the signed area of the parallelogram spanned by two vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Positive value when b is counterclockwise from a.
 */
inline double Cross(glm::dvec2 a, glm::dvec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Rotates a vector counterclockwise by 90 degrees.
 * @param v Vector to rotate.
 * @return A perpendicular vector with preserved length.
 */
inline glm::dvec2 Left(glm::dvec2 v) noexcept {
    return {-v.y, v.x};
}

/**
 * @brief Visits boundary edges in subtrees accepted by a spatial predicate.
 * @param index Built boundary index.
 * @param intersects Predicate testing subtree bounds.
 * @param visit Handler receiving an edge reference.
 * @param first First contained edge index.
 * @param last One past the final contained edge index.
 * @param node Index of the subtree bounds.
 */
template <typename Predicate, typename Visitor>
void VisitEdges(
    const EdgeIndex& index,
    const Predicate& intersects,
    const Visitor&   visit,
    std::size_t      first,
    std::size_t      last,
    std::size_t      node) {
    // Leaves use a straight scan to avoid an extra bounding record for every edge.
    if (first == last || !intersects(index.boxes_[node])) {
        return;
    }
    if (last - first <= 8) {
        for (; first < last; ++first) {
            visit(index.edges_[first]);
        }
        return;
    }

    const auto middle = first + (last - first) / 2;
    VisitEdges(index, intersects, visit, first, middle, node * 2);
    VisitEdges(index, intersects, visit, middle, last, node * 2 + 1);
}

/**
 * @brief Starts a planar boundary query at the root.
 * @param index Built boundary index.
 * @param intersects Predicate testing subtree bounds.
 * @param visit Handler receiving an edge reference.
 */
template <typename Predicate, typename Visitor>
void VisitEdges(const EdgeIndex& index, const Predicate& intersects, const Visitor& visit) {
    VisitEdges(index, intersects, visit, 0, index.edges_.size(), 1);
}

/**
 * @brief Tests whether a point lies inside the layer with even-odd fill.
 * @param index Built boundary index.
 * @param point Query point in local coordinates away from the tested boundaries.
 * @param ignoredRing Optional ring to omit when testing nesting.
 * @return True when the number of crossings is odd.
 */
[[nodiscard]] bool Contains(
    const EdgeIndex& index,
    glm::dvec2       point,
    std::size_t      ignoredRing = std::numeric_limits<std::size_t>::max()) noexcept;

/**
 * @brief Checks simple, disjoint rings and orients them with material to the left.
 * @param layer Layer whose rings will be normalized in original XY coordinates.
 * @param origin Mesh XY origin used to localize arithmetic.
 * @param stop Cooperative cancellation.
 * @param index Destination queried by the toolpath stage.
 * @return Failure or NONE.
 * @throws std::bad_alloc If indexing or normalization storage cannot be allocated.
 */
[[nodiscard]] SliceError
IndexContours(Layer& layer, glm::dvec2 origin, std::stop_token stop, EdgeIndex& index);

}

#endif
