/**
 * @file options.cc
 * @brief Share display fitting policy across desktop platforms.
 */

#include "platform.h"
#include "../components/module/base/metrics.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Fit a rounded, resizable client to the first display.
 * @param app Desktop display provider.
 * @return GPU options in logical points.
 */
UI::WindowOptions MakeOptions(const UI::Application& app) {
    /*
     * Keep native resize edges and caption controls. Only the tab strip's empty
     * regions may initiate a window move, including on a full-size AppKit title bar.
     */
    UI::WindowOptions options;
    options.titlebar_button_center_   = (kTabHeight + 6) / 2;
    options.title_                    = "Sr3D";
    options.render_mode_              = UI::RenderMode::GPU;
    options.custom_title_bar_         = true;
    options.client_drag_regions_only_ = true;
    options.min_width_                = 960;
    options.min_height_               = 600;
    options.width_                    = UsesClientChrome() ? 1680 : 1600;
    options.height_                   = UsesClientChrome() ? 1040 : 1000;
    /*
     * Reserve space for the desktop menu and task bar on laptop displays.
     */
    const auto screens = app.GetScreens();
    if (!screens.empty()) {
        const auto& screen = screens.front();
        const float scale  = UsesClientChrome() ? std::max(1.f, screen.scale_) : 1.f;
        const float fit    = std::clamp(
            std::min(
                (screen.width_ / scale - 44) / options.width_,
                (screen.height_ / scale - 110) / options.height_),
            .6f,
            1.f);
        options.width_  = static_cast<int>(options.width_ * fit);
        options.height_ = static_cast<int>(options.height_ * fit);
    }
    return options;
}

}
