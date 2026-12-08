/**
 * @file x11-visual.cc
 * @brief Resolves ARGB32 visuals without assuming that any depth-32 visual preserves alpha.
 */

#include "x11-visual.h"

#include <algorithm>
#include <cstdlib>
#include <memory>

namespace XOS::UI::Detail {

/**
 * @brief Locate an XRender direct picture format that matches Skia's BGRA bytes.
 * @param formats Borrowed XRender format reply.
 * @return Matching picture format or XCB_NONE.
 */
xcb_render_pictformat_t FindArgbPictureFormat(
    const xcb_render_query_pict_formats_reply_t& formats) {
    for (auto it = xcb_render_query_pict_formats_formats_iterator(&formats); it.rem;
         xcb_render_pictforminfo_next(&it)) {
        const auto& format = *it.data;
        const auto& direct = format.direct;
        if (format.type == XCB_RENDER_PICT_TYPE_DIRECT && format.depth == 32 &&
            direct.alpha_shift == 24 && direct.alpha_mask == 255 && direct.red_shift == 16 &&
            direct.red_mask == 255 && direct.green_shift == 8 && direct.green_mask == 255 &&
            direct.blue_shift == 0 && direct.blue_mask == 255) {
            return format.id;
        }
    }
    return XCB_NONE;
}

/**
 * @brief Find a screen-local visual that keeps the high byte for alpha.
 * @param connection Native XCB connection that owns the screen.
 * @param screen Screen whose root will parent the new drawable.
 * @param preferred Drawable IDs supported by EGL window configurations.
 * @return Chosen visual ID or XCB_NONE.
 */
xcb_visualid_t FindArgbVisual(
    xcb_connection_t*       connection,
    const xcb_screen_t&     screen,
    std::span<const EGLint> preferred) {
    const auto* setup  = xcb_get_setup(connection);
    bool        packed = false;
    for (auto it = xcb_setup_pixmap_formats_iterator(setup); it.rem; xcb_format_next(&it)) {
        packed |=
            it.data->depth == 32 && it.data->bits_per_pixel == 32 && it.data->scanline_pad <= 32;
    }
    if (!packed) {
        return XCB_NONE;
    }
    const auto cookie = xcb_render_query_pict_formats(connection);
    const std::unique_ptr<xcb_render_query_pict_formats_reply_t, decltype(&std::free)> formats(
        xcb_render_query_pict_formats_reply(connection, cookie, nullptr), std::free);
    if (!formats) {
        return XCB_NONE;
    }
    const auto argb = FindArgbPictureFormat(*formats);
    if (!argb) {
        return XCB_NONE;
    }

    // The Render and core setup screen lists use the same order.
    auto coreScreen   = xcb_setup_roots_iterator(setup);
    auto renderScreen = xcb_render_query_pict_formats_screens_iterator(formats.get());
    while (coreScreen.rem && renderScreen.rem && coreScreen.data->root != screen.root) {
        xcb_screen_next(&coreScreen);
        xcb_render_pictscreen_next(&renderScreen);
    }
    if (!coreScreen.rem || !renderScreen.rem) {
        return XCB_NONE;
    }
    xcb_visualid_t fallback = XCB_NONE;
    for (auto depth = xcb_render_pictscreen_depths_iterator(renderScreen.data); depth.rem;
         xcb_render_pictdepth_next(&depth)) {
        if (depth.data->depth != 32) {
            continue;
        }
        for (auto visual = xcb_render_pictdepth_visuals_iterator(depth.data); visual.rem;
             xcb_render_pictvisual_next(&visual)) {
            if (visual.data->format == argb) {
                const auto id = visual.data->visual;
                if (std::ranges::find(preferred, static_cast<EGLint>(id)) != preferred.end()) {
                    return id;
                }
                if (!fallback) {
                    fallback = id;
                }
            }
        }
    }
    return fallback;
}

}
