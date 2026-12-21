/**
 * @file desktop-egl-displays.h
 * @brief Retains initialized EGL providers for one native Linux desktop connection.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_DESKTOP_EGL_DISPLAYS_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_DESKTOP_EGL_DISPLAYS_H

#include "egl-driver.h"

#include <array>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Cache independent EGL providers for the lifetime of one desktop connection.
 */
class DesktopEglDisplays final {
public:

    /**
     * @brief Return a display, attempting each provider only once per native connection.
     * @param platform EGL X11 or Wayland platform.
     * @param native Xlib or Wayland display.
     * @param angle True to select the application-bundled ANGLE provider.
     * @param screen X11 screen index, or -1 for the platform default.
     * @return Display with its native driver, or an empty display after failure.
     */
    [[nodiscard]] EglDisplay Get(EGLenum platform, void* native, bool angle, int screen = -1);

    /**
     * @brief Release EGL resources before disconnecting the native display.
     */
    void Close() noexcept;

private:

    /**
     * @brief Cached initialization results for the system and ANGLE libraries.
     */
    std::array<std::optional<EglDisplay>, 2> displays_;
};

}

#endif
