/**
 * @file window-options.h
 * @brief Initial logical dimensions and renderer settings of an exclusive transparent window.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_WINDOW_OPTIONS_H
#define NXR_RENDER_PLATFORM_SHELL_WINDOW_OPTIONS_H

#include "../../isolated-options.h"
#include "window-anchor.h"

#include <string>

namespace XOS::Nerion {

/**
 * @brief Pass to DesktopWindow on the desktop event thread.
 */
struct DesktopWindowOptions {
    /**
     * @brief Application title exposed to the OS task switcher.
     */
    std::string title_{"Nerion"};

    /**
     * @brief Initial client width in logical units.
     */
    int width_{800};

    /**
     * @brief Initial client height in logical units.
     */
    int height_{600};

    /**
     * @brief Initial alignment on the display selected by the window system.
     */
    WindowAnchor anchor_{WindowAnchor::CENTER};

    /**
     * @brief Initial elevated stacking request where supported.
     */
    bool always_on_top_{};

    /**
     * @brief Device and diagnostics options. This window always preserves per-pixel alpha.
     */
    IsolatedOptions renderer_;
};

}

#endif
