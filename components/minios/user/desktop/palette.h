/**
 * @file palette.h
 * @brief Desktop theme tokens and shared panel drawing helpers.
 */

#ifndef MINIOS_USER_DESKTOP_PALETTE_H
#define MINIOS_USER_DESKTOP_PALETTE_H

#include "gfx/surface.h"

namespace XOS::MiniOS::User {

using Detail::Rect;
using Detail::Surface;

/*
 * XRGB8888 colors for text, focus, chrome and layered backgrounds.
 */
constexpr uint32_t kPaper     = 0xfbf8fb;
constexpr uint32_t kPanel     = 0xefe9f0;
constexpr uint32_t kBorder    = 0xcfbfcd;
constexpr uint32_t kInk       = 0x2b1e2d;
constexpr uint32_t kSecondary = 0x614d61;
constexpr uint32_t kAccent    = 0x9b3d28;
constexpr uint32_t kHighlight = 0xf1dcd6;
constexpr uint32_t kChrome    = 0x36263b;

/**
 * @brief Wraps printable text to a fixed panel width.
 * @param target Surface receiving the text.
 * @param bounds Available panel rectangle.
 * @param text Borrowed NUL-terminated text.
 * @param showEnd True to scroll the text to its end.
 * @param caret True to render an insertion caret after the last character.
 */
void PaintParagraph(
    const Surface& target,
    Rect           bounds,
    const char*    text,
    bool           showEnd,
    bool           caret) noexcept;

/**
 * @brief Paints a labeled keyboard or pointer control.
 * @param target Surface receiving the control.
 * @param bounds Control rectangle.
 * @param text Short ASCII control text.
 * @param active Whether the control is highlighted.
 */
void PaintButton(const Surface& target, Rect bounds, const char* text, bool active) noexcept;

}  // namespace XOS::MiniOS::User

#endif
