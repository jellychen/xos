/**
 * @file
 * @brief Locates an enclosing contour across disjoint and nested section islands.
 */

#ifndef PRINTER_SLICER_GEOMETRY_RING_INDEX_H
#define PRINTER_SLICER_GEOMETRY_RING_INDEX_H

#include "edge-index.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Sentinel for queries outside every ring or inside a hole.
 */
inline constexpr std::size_t kNoContour = std::numeric_limits<std::size_t>::max();

/**
 * @brief Locates the deepest enclosing ring using a bounding hierarchy.
 */
class RingIndex {
public:

    /**
     * @brief Indexes borrowed, disjoint simple rings in input XY.
     * @param rings Contours that remain valid for the index lifetime.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    explicit RingIndex(std::span<const Contour> rings);

    /**
     * @brief Checks whether every source boundary can be located.
     * @return False for nonfinite or degenerate rings.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Finds the deepest enclosing boundary, including holes.
     * @param point Input-coordinate point away from the tested boundaries.
     * @param ignored Optional boundary to omit, usually the source of a nesting sample.
     * @return Index into the original contour array, or kNoContour.
     */
    [[nodiscard]] std::size_t FindContaining(glm::dvec2 point, std::size_t ignored = kNoContour)
        const noexcept;

    /**
     * @brief Finds the material island currently containing an extrusion point.
     * @param point Point in input coordinates away from contour boundaries.
     * @return Enclosing exterior ring index, or kNoContour for void or exterior air.
     */
    [[nodiscard]] std::size_t FindIsland(glm::dvec2 point) const noexcept;

private:

    /**
     * @brief Bounding and size information for one source ring.
     */
    struct Item {
        /**
         * @brief Source ring index.
         */
        std::size_t ring_;
        /**
         * @brief Bounding rectangle in input XY.
         */
        Bounds box_;
        /**
         * @brief Absolute signed-area magnitude for ordering nested polygons.
         */
        long double area_;
    };

    /**
     * @brief Builds the bounding hierarchy of the requested range.
     * @param first First item in the range.
     * @param last Exclusive end of the range.
     * @param node Destination tree node.
     */
    void Build(std::size_t first, std::size_t last, std::size_t node);

    /**
     * @brief Searches one bounding subtree for the smallest enclosing ring.
     * @param point Input-coordinate query.
     * @param ignored Ring that should be skipped.
     * @param first First item in the subtree.
     * @param last Exclusive end of the subtree.
     * @param node Bounds node to test.
     * @param best Smallest containing item found so far, or null.
     */
    void Find(
        glm::dvec2   point,
        std::size_t  ignored,
        std::size_t  first,
        std::size_t  last,
        std::size_t  node,
        const Item*& best) const noexcept;

    /**
     * @brief Original, unpermuted contours owned by the caller.
     */
    std::span<const Contour> rings_;
    /**
     * @brief Ring metadata partitioned by bounding-box centers.
     */
    std::vector<Item> items_;
    /**
     * @brief Bounds of the implicit median-split tree.
     */
    std::vector<Bounds> boxes_;
};

}

#endif
