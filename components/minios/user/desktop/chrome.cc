/**
 * @file chrome.cc
 * @brief Lightweight desktop backdrop, window decorations and original app icons.
 */

#include "user/desktop/chrome.h"

namespace XOS::MiniOS::User {

/**
 * @brief Paints a panel with a five-pixel curve discretized for the software rasterizer.
 * @param target Clipped destination surface.
 * @param bounds Panel rectangle, at least ten pixels wide and high.
 * @param color XRGB fill color.
 */
void PaintRounded(const Surface& target, Rect bounds, uint32_t color) noexcept {
    constexpr int insets[] = {4, 2, 1, 1};
    target.Fill({bounds.x_, bounds.y_ + 4, bounds.width_, bounds.height_ - 8}, color);
    for (int row = 0; row < 4; ++row) {
        const int inset = insets[row];
        target.Fill({bounds.x_ + inset, bounds.y_ + row, bounds.width_ - 2 * inset, 1}, color);
        target.Fill(
            {bounds.x_ + inset, bounds.y_ + bounds.height_ - row - 1, bounds.width_ - 2 * inset, 1},
            color);
    }
}

/**
 * @brief Interpolates a narrow plum gradient and draws one tonal plane across the workspace.
 * @param target Clipped destination surface.
 * @param strip Current damage strip.
 */
void PaintWorkspace(const Surface& target, Rect strip) noexcept {
    for (int y = strip.y_; y < strip.y_ + strip.height_; ++y) {
        const uint32_t tone = static_cast<unsigned>(y) / 25;
        const uint32_t base = ((45 + tone) << 16) | ((24 + tone / 2) << 8) | (55 + tone / 2);
        target.Fill({strip.x_, y, strip.width_, 1}, base);

        /*
         * A second flat tone avoids a bitmap asset and leaves the windows as the focal point.
         */
        const int edge = 795 - (y - 180) * 2;
        if (y > 180 && edge < 800) {
            target.Fill({edge, y, 800 - edge, 1}, base + 0x0a0309);
        }
    }
}

/**
 * @brief Paints three distinct app symbols with a shared frame and consistent stroke weight.
 * @param target Clipped destination surface.
 * @param index Launcher index from the desktop.
 * @param x Icon frame origin on the horizontal axis.
 * @param y Icon frame origin on the vertical axis.
 */
void PaintAppIcon(const Surface& target, unsigned index, int x, int y) noexcept {
    if (index == 0) {
        PaintRounded(target, {x, y, 28, 28}, 0xb2553d);
        target.Fill({x + 5, y + 10, 18, 12}, 0xffc287);
        target.Fill({x + 5, y + 7, 8, 4}, 0xffc287);
        target.Fill({x + 6, y + 12, 16, 2}, 0xffd3a7);
    } else if (index == 1) {
        PaintRounded(target, {x, y, 28, 28}, 0x754a83);
        target.Fill({x + 7, y + 5, 14, 18}, 0xf9e8ff);
        target.Fill({x + 9, y + 11, 10, 1}, 0x754a83);
        target.Fill({x + 9, y + 14, 10, 1}, 0x754a83);
        target.Fill({x + 9, y + 17, 6, 1}, 0x754a83);
    } else {
        PaintRounded(target, {x, y, 28, 28}, 0x474169);
        target.Fill({x + 5, y + 6, 18, 16}, 0x211c32);
        for (int row = 0; row < 7; ++row) {
            const int inset = row < 4 ? row : 6 - row;
            target.Fill({x + 8 + inset, y + 10 + row, 2, 1}, 0xf0dffb);
        }
        target.Fill({x + 15, y + 16, 5, 1}, 0xf0dffb);
    }
}

/**
 * @brief Positions text in its rectangle without letting it overflow the right edge.
 * @param target Clipped destination surface.
 * @param bounds Text alignment region.
 * @param text Borrowed label.
 * @param color XRGB text color.
 * @param size Glyph width and height.
 */
void PaintCentered(
    const Surface& target,
    Rect           bounds,
    const char*    text,
    uint32_t       color,
    int            size) noexcept {
    int width = 0;
    for (const char* character = text; *character != '\0' && width < bounds.width_; ++character) {
        width += size;
    }
    const int inset = width < bounds.width_ ? (bounds.width_ - width) / 2 : 0;
    target.DrawText(
        text,
        bounds.x_ + inset,
        bounds.y_ + (bounds.height_ - size) / 2,
        bounds.x_ + bounds.width_,
        color,
        size);
}

}  // namespace XOS::MiniOS::User
