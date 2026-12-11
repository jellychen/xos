/**
 * @file pixel-rect.h
 * @brief Signed integer rectangles with inclusive left/top and exclusive right/bottom edges.
 */

#ifndef XOS_PICASSO_GEOMETRY_PIXEL_RECT_H
#define XOS_PICASSO_GEOMETRY_PIXEL_RECT_H

namespace XOS::Picasso {

/**
 * @brief Half-open pixel bounds with signed edges.
 */
struct PixelRect {
    /**
     * @brief Inclusive first pixel column.
     */
    int left_ = 0;

    /**
     * @brief Inclusive first pixel row.
     */
    int top_ = 0;

    /**
     * @brief Exclusive last pixel column.
     */
    int right_ = 0;

    /**
     * @brief Exclusive last pixel row.
     */
    int bottom_ = 0;

    /**
     * @brief Compares all four integer edges.
     * @param other Rectangle with the same edge convention.
     * @return Whether the rectangles have identical coordinates.
     */
    [[nodiscard]] bool operator==(const PixelRect& other) const noexcept = default;

    /**
     * @brief Checks whether the bounds touch any pixels.
     * @return True when either axis has zero extent.
     */
    [[nodiscard]] bool IsEmpty() const noexcept {
        return left_ >= right_ || top_ >= bottom_;
    }

    /**
     * @brief Intersects two half-open pixel rectangles.
     * @param other Bounds in the same coordinate system.
     * @return Common bounds, which can be empty.
     */
    [[nodiscard]] PixelRect Intersect(PixelRect other) const noexcept;
};

}

#endif
