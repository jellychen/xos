/**
 * @file chrome.h
 * @brief Palette and raster primitives for the MiniOS desktop shell.
 */

#ifndef MINIOS_USER_DESKTOP_CHROME_H
#define MINIOS_USER_DESKTOP_CHROME_H

#include "user/desktop/palette.h"

namespace XOS::MiniOS::User {

/*
 * Window chrome and dock colors are independent of the application panel palette.
 */
constexpr uint32_t kTopBar        = 0x211923;
constexpr uint32_t kDock          = 0x2b222d;
constexpr uint32_t kDockActive    = 0x47334a;
constexpr uint32_t kDockHover     = 0x3a2b3d;
constexpr uint32_t kDesktopFocus  = 0xffa47d;
constexpr uint32_t kOverviewPanel = 0x2f2536;
constexpr uint32_t kChromeText    = 0xf8f0f4;
constexpr uint32_t kChromeMuted   = 0xd2c0ce;

/**
 * @brief Fills a panel with small, pixel-snapped corners.
 * @param target Current damaged screen strip.
 * @param bounds Panel rectangle.
 * @param color XRGB fill color.
 */
void PaintRounded(const Surface& target, Rect bounds, uint32_t color) noexcept;

/**
 * @brief Paints the original MiniOS plum workspace background.
 * @param target Current damaged screen strip.
 * @param strip Screen coordinates clipped to that strip.
 */
void PaintWorkspace(const Surface& target, Rect strip) noexcept;

/**
 * @brief Draws a 28-pixel launcher icon using only native raster operations.
 * @param target Current damaged screen strip.
 * @param index Files, Notes or Terminal launcher index.
 * @param x Left edge of the icon frame.
 * @param y Top edge of the icon frame.
 */
void PaintAppIcon(const Surface& target, unsigned index, int x, int y) noexcept;

/**
 * @brief Paints centered text within a control or status bar.
 * @param target Current damaged screen strip.
 * @param bounds Available text rectangle.
 * @param text NUL-terminated ASCII label.
 * @param color XRGB text color.
 * @param size Bitmap glyph width and height.
 */
void PaintCentered(
    const Surface& target,
    Rect           bounds,
    const char*    text,
    uint32_t       color,
    int            size = 12) noexcept;

}  // namespace XOS::MiniOS::User

#endif
