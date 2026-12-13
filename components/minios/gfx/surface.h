/**
 * @file surface.h
 * @brief Clipped raster operations on an XRGB8888 framebuffer.
 */

#ifndef MINIOS_GFX_SURFACE_H
#define MINIOS_GFX_SURFACE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Half-open rectangle in framebuffer pixel coordinates.
 */
struct Rect {
    /**
     * @brief Left edge.
     */
    int x_;

    /**
     * @brief Top edge.
     */
    int y_;

    /**
     * @brief Width in pixels.
     */
    int width_;

    /**
     * @brief Height in pixels.
     */
    int height_;
};

/**
 * @brief Borrowed, tightly packed framebuffer with a writable clip rectangle.
 */
class Surface {
public:

    /**
     * @brief Binds a linear pixel buffer for this surface's lifetime.
     * @param pixels Writable buffer of bounds width times height pixels.
     * @param bounds Screen coordinates represented by this pixel buffer.
     */
    Surface(uint32_t* pixels, Rect bounds) noexcept;

    /**
     * @brief Fills a clipped rectangle with a single color.
     * @param bounds Rectangle to paint.
     * @param color Pixel in 0x00RRGGBB form.
     */
    void Fill(Rect bounds, uint32_t color) const noexcept;

    /**
     * @brief Draws single-line, fixed-width ASCII text up to the supplied right edge.
     * @param text NUL-terminated text borrowed for the call.
     * @param x Left edge in pixels.
     * @param y Top edge in pixels.
     * @param right Exclusive right edge in pixels.
     * @param color Pixel in 0x00RRGGBB form.
     * @param size Width and height of one rendered glyph, in pixels.
     */
    void DrawText(const char* text, int x, int y, int right, uint32_t color, int size = 12)
        const noexcept;

private:

    /**
     * @brief Borrowed framebuffer pixels.
     */
    uint32_t* pixels_;

    /**
     * @brief Full framebuffer dimensions.
     */
    Rect bounds_;
};

/**
 * @brief Tests whether a pixel belongs to a half-open rectangle.
 * @param bounds Rectangle to test.
 * @param x Horizontal pixel coordinate.
 * @param y Vertical pixel coordinate.
 * @return True for points inside the rectangle.
 */
[[nodiscard]] bool Contains(Rect bounds, int x, int y) noexcept;

/**
 * @brief Encloses both rectangles with the smallest containing rectangle.
 * @param first One damage rectangle.
 * @param second Additional damage rectangle.
 * @return The union, or the nonempty operand if one is empty.
 */
[[nodiscard]] Rect Union(Rect first, Rect second) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
