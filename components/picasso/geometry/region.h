/**
 * @file region.h
 * @brief Exact integer pixel sets for clipping, damage accumulation and path conversion.
 */

#ifndef XOS_PICASSO_GEOMETRY_REGION_H
#define XOS_PICASSO_GEOMETRY_REGION_H

#include "path-operation.h"
#include "pixel-rect.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::Picasso {

/**
 * @brief Relationship of a nonempty query rectangle to an integer region.
 */
enum class RegionOverlap {
    /**
     * @brief No query pixels belong to the region.
     */
    OUTSIDE,

    /**
     * @brief Only some query pixels belong to the region.
     */
    PARTIAL,

    /**
     * @brief All query pixels belong to the region.
     */
    INSIDE,
};

/**
 * @brief Stores canonical horizontal bands of disjoint pixel rectangles.
 * @details Empty and rectangular regions use inline storage. Copies share immutable complex bands.
 */
class Region {
public:

    /**
     * @brief Constructs an empty pixel set.
     */
    Region() noexcept = default;

    /**
     * @brief Constructs a single rectangle without allocating storage.
     * @param rectangle Signed pixel edges. Empty or inverted rectangles produce an empty region.
     */
    Region(PixelRect rectangle) noexcept;

    /**
     * @brief Unites an unordered list of possibly overlapping pixel rectangles.
     * @param rectangles Input edges, borrowed during construction.
     */
    explicit Region(std::span<const PixelRect> rectangles);

    /**
     * @brief Scan-converts the path to a binary integer pixel set inside a finite clip.
     * @param path Pixel-space geometry. Open contours are implicitly closed.
     * @param clip Allowed pixels, including any disconnected parts and holes.
     * @param rule Winding convention used to select the interior.
     * @param tolerance Maximum curve approximation error in pixels.
     * @return Filled pixels after intersection with the clip.
     */
    [[nodiscard]] static Region FromPath(
        const Path&   path,
        const Region& clip,
        FillRule      rule      = FillRule::WINDING,
        double        tolerance = 0.1);

    /**
     * @brief Traces the outer and inner contours of the covered pixels.
     * @return A winding path suitable for filling or stroking, without internal rectangle seams.
     * @throws std::invalid_argument If an edge exceeds the supported Path coordinate range.
     */
    [[nodiscard]] Path ToPath() const;

    /**
     * @brief Tests whether the set has zero area.
     * @return True for an empty region.
     */
    [[nodiscard]] bool IsEmpty() const noexcept;

    /**
     * @brief Tests whether the pixel set is one rectangle.
     * @return True for a single nonempty rectangle.
     */
    [[nodiscard]] bool IsRect() const noexcept;

    /**
     * @brief Gets the smallest rectangle containing every pixel.
     * @return Bounding edges, or four zeroes for an empty region.
     */
    [[nodiscard]] PixelRect Bounds() const noexcept;

    /**
     * @brief Borrows disjoint rectangles ordered by band and then by column.
     * @return View valid until reassignment, mutation or destruction of this region.
     */
    [[nodiscard]] std::span<const PixelRect> Rectangles() const noexcept;

    /**
     * @brief Finds the horizontal runs containing a scan row without allocating.
     * @param y Integer row coordinate.
     * @return Borrowed rectangles in increasing column order; their top/bottom bound the band.
     */
    [[nodiscard]] std::span<const PixelRect> Row(int y) const noexcept;

    /**
     * @brief Tests one integer pixel using half-open edge semantics.
     * @param x Pixel column.
     * @param y Pixel row.
     * @return Whether the pixel belongs to this region.
     */
    [[nodiscard]] bool Contains(int x, int y) const noexcept;

    /**
     * @brief Classifies the coverage of a rectangle, including holes.
     * @param rectangle Query in region coordinates.
     * @return Outside for an empty query, otherwise outside, partial or inside.
     */
    [[nodiscard]] RegionOverlap Classify(PixelRect rectangle) const noexcept;

    /**
     * @brief Tests for any shared pixel.
     * @param other Region in the same coordinates.
     * @return Whether the intersection has positive area.
     */
    [[nodiscard]] bool Intersects(const Region& other) const noexcept;

    /**
     * @brief Tests full coverage of another nonempty region.
     * @param other Region to test.
     * @return Whether every pixel of the nonempty argument is covered.
     */
    [[nodiscard]] bool Contains(const Region& other) const noexcept;

    /**
     * @brief Applies one of the five set operations to two integer pixel sets.
     * @param other Second operand.
     * @param operation Union, intersection, difference, reverse difference or exclusive-or.
     * @return Canonical region containing the selected pixels.
     */
    [[nodiscard]] Region Combine(const Region& other, PathOperation operation) const;

    /**
     * @brief Accumulates a damaged rectangle into this region.
     * @param rectangle Additional device pixels. Overlaps are stored only once.
     */
    void Add(PixelRect rectangle);

    /**
     * @brief Adds both interiors.
     * @param other Region in the same coordinates.
     * @return Canonical result of the operation.
     */
    [[nodiscard]] Region Union(const Region& other) const {
        return Combine(other, PathOperation::UNION);
    }

    /**
     * @brief Retains pixels shared by both operands.
     * @param other Region in the same coordinates.
     * @return Canonical result of the operation.
     */
    [[nodiscard]] Region Intersect(const Region& other) const {
        return Combine(other, PathOperation::INTERSECTION);
    }

    /**
     * @brief Removes pixels in the second operand.
     * @param other Region in the same coordinates.
     * @return Canonical result of the operation.
     */
    [[nodiscard]] Region Subtract(const Region& other) const {
        return Combine(other, PathOperation::DIFFERENCE);
    }

    /**
     * @brief Retains pixels belonging to exactly one operand.
     * @param other Region in the same coordinates.
     * @return Canonical result of the operation.
     */
    [[nodiscard]] Region Xor(const Region& other) const {
        return Combine(other, PathOperation::XOR);
    }

    /**
     * @brief Translates pixels, clipping overflow to the representable integer edges.
     * @param dx Horizontal displacement.
     * @param dy Vertical displacement.
     * @return Shifted pixel set.
     */
    [[nodiscard]] Region Translated(int dx, int dy) const;

    /**
     * @brief Compares pixel membership independent of the original rectangle decomposition.
     * @param other Region to compare.
     * @return Whether the regions contain exactly the same pixels.
     */
    [[nodiscard]] bool operator==(const Region& other) const noexcept;

private:

    /**
     * @brief Adopts already sorted and vertically coalesced pixel bands.
     * @param rectangles Canonical rectangles whose storage may be transferred.
     * @param bounds Exact enclosing bounds when already known, or empty to compute them.
     * @return Compact empty, rectangular or complex representation.
     */
    [[nodiscard]] static Region FromBands(std::vector<PixelRect> rectangles, PixelRect bounds = {});

    /**
     * @brief Enclosing rectangle, also the inline storage for a single rectangle.
     */
    PixelRect bounds_{};

    /**
     * @brief Immutable canonical rectangles for a complex region.
     */
    std::shared_ptr<const std::vector<PixelRect>> bands_;
};

}

#endif
