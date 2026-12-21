/**
 * @file win32-cursor.cc
 * @brief Maps portable cursor styles to Win32 system and bitmap cursors.
 */

#include "win32-window.h"

#include "include/core/SkBitmap.h"

#include <algorithm>
#include <cstring>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Map cursor semantics to the shared Win32 system cursor resource IDs.
 * @param shape Requested CSS cursor.
 * @return Shared cursor, or null for a hidden cursor.
 */
HCURSOR SystemCursor(CursorKind shape) {
    int id = 32512;
    switch (shape) {
    case CursorKind::NONE:          return nullptr;
    case CursorKind::TEXT:
    case CursorKind::VERTICAL_TEXT: id = 32513; break;
    case CursorKind::WAIT:          id = 32514; break;
    case CursorKind::PROGRESS:      id = 32650; break;
    case CursorKind::CROSSHAIR:
    case CursorKind::CELL:
    case CursorKind::ZOOM_IN:
    case CursorKind::ZOOM_OUT:      id = 32515; break;
    case CursorKind::POINTER:
    case CursorKind::COPY:
    case CursorKind::ALIAS:
    case CursorKind::CONTEXT_MENU:
    case CursorKind::GRAB:
    case CursorKind::GRABBING:      id = 32649; break;
    case CursorKind::HELP:          id = 32651; break;
    case CursorKind::E_RESIZE:
    case CursorKind::W_RESIZE:
    case CursorKind::EW_RESIZE:
    case CursorKind::COL_RESIZE:    id = 32644; break;
    case CursorKind::N_RESIZE:
    case CursorKind::S_RESIZE:
    case CursorKind::NS_RESIZE:
    case CursorKind::ROW_RESIZE:    id = 32645; break;
    case CursorKind::NE_RESIZE:
    case CursorKind::SW_RESIZE:
    case CursorKind::NESW_RESIZE:   id = 32643; break;
    case CursorKind::NW_RESIZE:
    case CursorKind::SE_RESIZE:
    case CursorKind::NWSE_RESIZE:   id = 32642; break;
    case CursorKind::MOVE:
    case CursorKind::ALL_SCROLL:    id = 32646; break;
    case CursorKind::NO_DROP:
    case CursorKind::NOT_ALLOWED:   id = 32648; break;
    default:                         break;
    }
    return LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
}

/**
 * @brief Create a top-down alpha-blended cursor with a validated hotspot.
 * @param cursor Portable custom cursor.
 * @return Owned Win32 cursor, or null if the image cannot be installed.
 */
HCURSOR ImageCursor(const Cursor& cursor) {
    SkBitmap bitmap;
    if (!RasterizeCursor(cursor, bitmap)) {
        return nullptr;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize        = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth       = bitmap.width();
    info.bmiHeader.biHeight      = -bitmap.height();
    info.bmiHeader.biPlanes      = 1;
    info.bmiHeader.biBitCount    = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels                 = nullptr;
    auto  color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!color) {
        return nullptr;
    }
    std::memcpy(pixels, bitmap.getPixels(), bitmap.computeByteSize());
    auto     mask = CreateBitmap(bitmap.width(), bitmap.height(), 1, 1, nullptr);
    ICONINFO icon{};
    icon.fIcon    = FALSE;
    icon.xHotspot = std::clamp(cursor.hot_x_, 0, bitmap.width() - 1);
    icon.yHotspot = std::clamp(cursor.hot_y_, 0, bitmap.height() - 1);
    icon.hbmColor = color;
    icon.hbmMask  = mask;
    auto native   = mask ? CreateIconIndirect(&icon) : nullptr;
    if (mask) {
        DeleteObject(mask);
    }
    DeleteObject(color);
    return native;
}

}

/**
 * @brief Apply a resolved cursor while leaving non-client sizing to Win32.
 * @param cursor Shape or custom bitmap for the client area.
 */
void Win32Window::SetNativeCursor(const Cursor& cursor) {
    const auto previous = custom_cursor_;
    custom_cursor_      = ImageCursor(cursor);
    client_cursor_      = custom_cursor_ ? custom_cursor_ : SystemCursor(cursor.shape_);
    if (pointer_tracking_) {
        ::SetCursor(client_cursor_);
    }
    if (previous) {
        DestroyIcon(previous);
    }
}

/**
 * @brief Release a cursor built by the application.
 */
void Win32Window::ReleaseNativeCursor() noexcept {
    if (custom_cursor_) {
        DestroyIcon(custom_cursor_);
        custom_cursor_ = nullptr;
    }
}

}
