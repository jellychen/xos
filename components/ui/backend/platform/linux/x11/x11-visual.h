/**
 * @file x11-visual.h
 * @brief Matches X11 picture formats and visuals to native BGRA pixel storage.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_X11_VISUAL_H
#define NXR_UI_BACKEND_PLATFORM_X11_VISUAL_H

#include <xcb/render.h>

namespace XOS::UI::Detail {

/**
 * @brief Identify the standard premultiplied ARGB32 picture format.
 * @param formats Borrowed XRender format reply.
 * @return Matching picture format or XCB_NONE.
 */
[[nodiscard]] xcb_render_pictformat_t FindArgbPictureFormat(
    const xcb_render_query_pict_formats_reply_t& formats);

/**
 * @brief Match an alpha-capable X11 visual to the screen's standard ARGB32 picture format.
 * @param connection Native XCB connection that owns the screen.
 * @param screen Screen whose root will parent the new drawable.
 * @return Matching visual, or XCB_NONE if the screen does not support ARGB32 windows.
 */
[[nodiscard]] xcb_visualid_t FindArgbVisual(
    xcb_connection_t*   connection,
    const xcb_screen_t& screen);

}

#endif
