/**
 * @file x11-cursor.cc
 * @brief Installs native X11 system cursors and ARGB custom cursors.
 */

#include "x11-window.h"

#include "x11-connection.h"

#include "include/core/SkBitmap.h"

#include <X11/cursorfont.h>
#include <xcb/render.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Map CSS cursor semantics to the native X cursor font.
 * @param shape Requested portable cursor.
 * @return Glyph to use for the native fallback.
 */
unsigned SystemGlyph(CursorKind shape) {
    switch (shape) {
    case CursorKind::POINTER:
    case CursorKind::CONTEXT_MENU:
    case CursorKind::GRAB:
    case CursorKind::GRABBING:      return XC_hand2;
    case CursorKind::TEXT:
    case CursorKind::VERTICAL_TEXT: return XC_xterm;
    case CursorKind::HELP:          return XC_question_arrow;
    case CursorKind::WAIT:
    case CursorKind::PROGRESS:      return XC_watch;
    case CursorKind::CELL:
    case CursorKind::CROSSHAIR:
    case CursorKind::ZOOM_IN:
    case CursorKind::ZOOM_OUT:      return XC_crosshair;
    case CursorKind::NO_DROP:
    case CursorKind::NOT_ALLOWED:   return XC_pirate;
    case CursorKind::MOVE:
    case CursorKind::ALL_SCROLL:    return XC_fleur;
    case CursorKind::E_RESIZE:      return XC_right_side;
    case CursorKind::W_RESIZE:      return XC_left_side;
    case CursorKind::N_RESIZE:      return XC_top_side;
    case CursorKind::S_RESIZE:      return XC_bottom_side;
    case CursorKind::NE_RESIZE:
    case CursorKind::NESW_RESIZE:   return XC_top_right_corner;
    case CursorKind::NW_RESIZE:
    case CursorKind::NWSE_RESIZE:   return XC_top_left_corner;
    case CursorKind::SE_RESIZE:     return XC_bottom_right_corner;
    case CursorKind::SW_RESIZE:     return XC_bottom_left_corner;
    case CursorKind::EW_RESIZE:
    case CursorKind::COL_RESIZE:    return XC_sb_h_double_arrow;
    case CursorKind::NS_RESIZE:
    case CursorKind::ROW_RESIZE:    return XC_sb_v_double_arrow;
    default:                         return XC_left_ptr;
    }
}

/**
 * @brief Find the standard premultiplied 32-bit ARGB XRender picture format.
 * @param connection Active XCB connection.
 * @return Server format ID, or zero when the format is unavailable.
 */
xcb_render_pictformat_t GetArgbFormat(xcb_connection_t* connection) {
    const auto cookie = xcb_render_query_pict_formats(connection);
    auto*      reply  = xcb_render_query_pict_formats_reply(connection, cookie, nullptr);
    if (!reply) {
        return XCB_NONE;
    }
    xcb_render_pictformat_t result = XCB_NONE;
    for (auto it = xcb_render_query_pict_formats_formats_iterator(reply); it.rem;
         xcb_render_pictforminfo_next(&it)) {
        const auto& format = *it.data;
        const auto& direct = format.direct;
        if (format.type == XCB_RENDER_PICT_TYPE_DIRECT && format.depth == 32 &&
            direct.alpha_shift == 24 && direct.alpha_mask == 255 && direct.red_shift == 16 &&
            direct.red_mask == 255 && direct.green_shift == 8 && direct.green_mask == 255 &&
            direct.blue_shift == 0 && direct.blue_mask == 255) {
            result = format.id;
            break;
        }
    }
    std::free(reply);
    return result;
}

/**
 * @brief Upload the immutable cursor bitmap into one server-side cursor.
 * @param connection Active XCB connection.
 * @param window Parent drawable used to create the backing pixmap.
 * @param cursor Portable image and hotspot.
 * @return Owned cursor ID, or zero on failure.
 */
xcb_cursor_t
ImageCursor(xcb_connection_t* connection, xcb_window_t window, const XOS::UI::Cursor& cursor) {
    SkBitmap bitmap;
    if (!RasterizeCursor(cursor, bitmap)) {
        if (cursor.shape_ != CursorKind::NONE ||
            !bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(1, 1))) {
            return XCB_CURSOR_NONE;
        }
        bitmap.eraseColor(SK_ColorTRANSPARENT);
    }
    const auto format = GetArgbFormat(connection);
    if (!format) {
        return XCB_CURSOR_NONE;
    }
    const auto width   = static_cast<std::uint16_t>(bitmap.width());
    const auto height  = static_cast<std::uint16_t>(bitmap.height());
    const auto pixmap  = xcb_generate_id(connection);
    const auto gc      = xcb_generate_id(connection);
    const auto picture = xcb_generate_id(connection);
    const auto handle  = xcb_generate_id(connection);
    xcb_create_pixmap(connection, 32, pixmap, window, width, height);
    xcb_create_gc(connection, gc, pixmap, 0, nullptr);
    xcb_put_image(
        connection,
        XCB_IMAGE_FORMAT_Z_PIXMAP,
        pixmap,
        gc,
        width,
        height,
        0,
        0,
        0,
        32,
        static_cast<std::uint32_t>(bitmap.computeByteSize()),
        static_cast<const std::uint8_t*>(bitmap.getPixels()));
    xcb_render_create_picture(connection, picture, pixmap, format, 0, nullptr);
    const auto request = xcb_render_create_cursor_checked(
        connection,
        handle,
        picture,
        std::clamp(cursor.hot_x_, 0, bitmap.width() - 1),
        std::clamp(cursor.hot_y_, 0, bitmap.height() - 1));
    xcb_render_free_picture(connection, picture);
    xcb_free_gc(connection, gc);
    xcb_free_pixmap(connection, pixmap);
    if (auto* error = xcb_request_check(connection, request)) {
        std::free(error);
        return XCB_CURSOR_NONE;
    }
    return handle;
}

}

/**
 * @brief Replace the cursor resource installed on the native X11 window.
 * @param cursor Resolved cursor style with native fallback.
 */
void X11Window::SetNativeCursor(const XOS::UI::Cursor& cursor) {
    auto* connection = backend_.connection_;
    if (!xid_ || !connection) {
        return;
    }
    auto handle = ImageCursor(connection, xid_, cursor);
    if (!handle) {
        handle = static_cast<xcb_cursor_t>(
            XCreateFontCursor(backend_.display_, SystemGlyph(cursor.shape_)));
        XFlush(backend_.display_);
    }
    const std::uint32_t attribute[]{handle};
    xcb_change_window_attributes(connection, xid_, XCB_CW_CURSOR, attribute);
    if (const auto previous = std::exchange(cursor_handle_, handle)) {
        xcb_free_cursor(connection, previous);
    }
    xcb_flush(connection);
}

}
