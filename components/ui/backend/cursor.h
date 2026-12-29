/**
 * @file cursor.h
 * @brief Defines CSS-style desktop cursor shapes and optional raster images.
 */

#ifndef NXR_UI_BACKEND_CURSOR_H
#define NXR_UI_BACKEND_CURSOR_H

#include "include/core/SkImage.h"

#include <filesystem>
#include <optional>
#include <string_view>

class SkBitmap;

namespace XOS::UI {

/**
 * @brief CSS cursor keywords mapped to the desktop's native pointer system.
 */
enum class CursorKind {
    /**
     * @brief Choose the control's default cursor.
     */
    AUTO,

    /**
     * @brief Standard arrow.
     */
    ARROW,

    /**
     * @brief Hide the pointer.
     */
    NONE,

    /**
     * @brief Context menu is available.
     */
    CONTEXT_MENU,

    /**
     * @brief Help is available.
     */
    HELP,

    /**
     * @brief Pointing hand for an action.
     */
    POINTER,

    /**
     * @brief Busy while input remains available.
     */
    PROGRESS,

    /**
     * @brief Waiting for work.
     */
    WAIT,

    /**
     * @brief Select a grid cell.
     */
    CELL,

    /**
     * @brief Precise crosshair.
     */
    CROSSHAIR,

    /**
     * @brief Horizontal text insertion.
     */
    TEXT,

    /**
     * @brief Vertical text insertion.
     */
    VERTICAL_TEXT,

    /**
     * @brief Create a link or alias.
     */
    ALIAS,

    /**
     * @brief Copy the item.
     */
    COPY,

    /**
     * @brief Move an item.
     */
    MOVE,

    /**
     * @brief Drop is unavailable.
     */
    NO_DROP,

    /**
     * @brief Action is unavailable.
     */
    NOT_ALLOWED,

    /**
     * @brief Open hand for a draggable item.
     */
    GRAB,

    /**
     * @brief Closed hand during dragging.
     */
    GRABBING,

    /**
     * @brief Resize to the right.
     */
    E_RESIZE,

    /**
     * @brief Resize upward.
     */
    N_RESIZE,

    /**
     * @brief Resize upward and right.
     */
    NE_RESIZE,

    /**
     * @brief Resize upward and left.
     */
    NW_RESIZE,

    /**
     * @brief Resize downward.
     */
    S_RESIZE,

    /**
     * @brief Resize downward and right.
     */
    SE_RESIZE,

    /**
     * @brief Resize downward and left.
     */
    SW_RESIZE,

    /**
     * @brief Resize to the left.
     */
    W_RESIZE,

    /**
     * @brief Resize horizontally.
     */
    EW_RESIZE,

    /**
     * @brief Resize vertically.
     */
    NS_RESIZE,

    /**
     * @brief Resize along the northeast diagonal.
     */
    NESW_RESIZE,

    /**
     * @brief Resize along the northwest diagonal.
     */
    NWSE_RESIZE,

    /**
     * @brief Adjust a column divider.
     */
    COL_RESIZE,

    /**
     * @brief Adjust a row divider.
     */
    ROW_RESIZE,

    /**
     * @brief Scroll in any direction.
     */
    ALL_SCROLL,

    /**
     * @brief Zoom in.
     */
    ZOOM_IN,

    /**
     * @brief Zoom out.
     */
    ZOOM_OUT,

    /**
     * @brief Use an ancestor's cursor as an explicit CSS override.
     */
    INHERIT,
};

/**
 * @brief The chosen native cursor, with an optional image and fallback keyword.
 */
struct Cursor {
    /**
     * @brief System shape used when no custom image can be shown.
     */
    CursorKind shape_ = CursorKind::AUTO;

    /**
     * @brief Optional immutable CPU image for the native cursor.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Horizontal image hotspot in pixels, measured from the left.
     */
    int hot_x_ = 0;

    /**
     * @brief Vertical image hotspot in pixels, measured from the top.
     */
    int hot_y_ = 0;

    /**
     * @brief Compare the cursor shapes, image identities and hotspots.
     * @param other Cursor to compare.
     * @return True when the same cursor is already installed.
     */
    bool operator==(const Cursor& other) const noexcept = default;
};

/**
 * @brief Parse a CSS keyword or local image candidates followed by a fallback keyword.
 * @param style CSS cursor value.
 * @param directory Directory used to resolve relative asset URLs.
 * @return Parsed cursor or no value when the syntax is invalid.
 */
[[nodiscard]] std::optional<Cursor> ParseCursorStyle(
    std::string_view             style,
    const std::filesystem::path& directory = {});

/**
 * @brief Return the CSS spelling of a system cursor.
 * @param shape Cursor keyword.
 * @return Static keyword used by native theme loaders.
 */
[[nodiscard]] std::string_view GetCursorKeyword(CursorKind shape) noexcept;

/**
 * @brief Copy a bounded custom cursor into a native premultiplied BGRA raster.
 * @param cursor Cursor containing a CPU-backed source image.
 * @param bitmap Destination retaining the raster after return.
 * @return True when the image is usable.
 */
[[nodiscard]] bool RasterizeCursor(const Cursor& cursor, SkBitmap& bitmap);

}

#endif
