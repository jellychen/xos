/**
 * @file surface.cc
 * @brief Integer rectangle clipping and bitmap-font rasterization.
 */

#include "gfx/surface.h"

#include "gfx/font.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Selects the smaller coordinate.
 * @param first One integer coordinate.
 * @param second Other integer coordinate.
 * @return Minimum of the coordinates.
 */
int Min(int first, int second) noexcept {
    return first < second ? first : second;
}

/**
 * @brief Selects the larger coordinate.
 * @param first One integer coordinate.
 * @param second Other integer coordinate.
 * @return Maximum of the coordinates.
 */
int Max(int first, int second) noexcept {
    return first > second ? first : second;
}

/**
 * @brief Clips one half-open rectangle to another.
 * @param first Source rectangle.
 * @param second Clip rectangle.
 * @return Common area, with zero extent on a disjoint axis.
 */
Rect Intersect(Rect first, Rect second) noexcept {
    const int x      = Max(first.x_, second.x_);
    const int y      = Max(first.y_, second.y_);
    const int right  = Min(first.x_ + first.width_, second.x_ + second.width_);
    const int bottom = Min(first.y_ + first.height_, second.y_ + second.height_);
    return {x, y, Max(0, right - x), Max(0, bottom - y)};
}

}  // namespace

/**
 * @brief Associates one tightly packed strip with its screen coordinates.
 * @param pixels Borrowed XRGB8888 strip storage.
 * @param bounds Screen coordinates represented by this strip.
 */
Surface::Surface(uint32_t* pixels, Rect bounds) noexcept : pixels_(pixels), bounds_(bounds) {
}

/**
 * @brief Sets pixels inside both the requested rectangle and the current clip.
 * @param bounds Requested rectangle.
 * @param color XRGB8888 pixel.
 */
void Surface::Fill(Rect bounds, uint32_t color) const noexcept {
    const Rect area = Intersect(bounds, bounds_);
    for (int row = 0; row < area.height_; ++row) {
        if (area.width_ == 0) {
            break;
        }
        uint32_t* pixel =
            pixels_ + (area.y_ + row - bounds_.y_) * bounds_.width_ + area.x_ - bounds_.x_;
        for (int column = 0; column < area.width_; ++column) {
            pixel[column] = color;
        }
    }
}

/**
 * @brief Rasterizes monochrome glyphs and skips text outside the applicable clip.
 * @param text NUL-terminated text.
 * @param x Left edge in pixels.
 * @param y Top edge in pixels.
 * @param right Exclusive right text boundary.
 * @param color XRGB8888 glyph color.
 * @param size Square pixel size of one rendered glyph.
 */
void Surface::DrawText(const char* text, int x, int y, int right, uint32_t color, int size)
    const noexcept {
    const int advance = size;
    if (y + advance <= bounds_.y_ || y >= bounds_.y_ + bounds_.height_) {
        return;
    }
    for (; *text != '\0' && x + advance <= right; ++text, x += advance) {
        if (x + advance <= bounds_.x_ || x >= bounds_.x_ + bounds_.width_) {
            continue;
        }

        const uint8_t* glyph = GetGlyph(static_cast<unsigned char>(*text));
        for (int row = 0; row < 8; ++row) {
            for (int column = 0; column < 8; ++column) {
                if ((glyph[row] & (1u << column)) != 0) {
                    const int left = column * size / 8;
                    const int top  = row * size / 8;
                    Fill(
                        {x + left,
                         y + top,
                         (column + 1) * size / 8 - left,
                         (row + 1) * size / 8 - top},
                        color);
                }
            }
        }
    }
}

/**
 * @brief Applies the same half-open edges used for raster clipping to hit testing.
 * @param bounds Rectangle to test.
 * @param x Horizontal coordinate.
 * @param y Vertical coordinate.
 * @return Whether the point is inside the rectangle.
 */
bool Contains(Rect bounds, int x, int y) noexcept {
    return x >= bounds.x_ && x < bounds.x_ + bounds.width_ && y >= bounds.y_ &&
           y < bounds.y_ + bounds.height_;
}

/**
 * @brief Extends a damage region to include an additional area.
 * @param first First rectangle.
 * @param second Second rectangle.
 * @return One rectangle containing every damaged pixel.
 */
Rect Union(Rect first, Rect second) noexcept {
    if (first.width_ == 0 || first.height_ == 0) {
        return second;
    }
    if (second.width_ == 0 || second.height_ == 0) {
        return first;
    }

    const int x      = Min(first.x_, second.x_);
    const int y      = Min(first.y_, second.y_);
    const int right  = Max(first.x_ + first.width_, second.x_ + second.width_);
    const int bottom = Max(first.y_ + first.height_, second.y_ + second.height_);
    return {x, y, right - x, bottom - y};
}

}  // namespace XOS::MiniOS::Detail
