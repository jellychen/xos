/**
 * @file backends.h
 * @brief Declares the two native Linux connection factories.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_BACKENDS_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_BACKENDS_H

#include "backend/platform/desktop-backend.h"

namespace XOS::UI::Detail {

/**
 * @brief Connect directly to the configured X11 server.
 * @return Owned runtime, or null when the server is unavailable.
 */
[[nodiscard]] std::unique_ptr<DesktopBackend> CreateX11Backend();

/**
 * @brief Connect directly to the configured Wayland compositor.
 * @return Owned runtime, or null when the compositor is unavailable.
 */
[[nodiscard]] std::unique_ptr<DesktopBackend> CreateWaylandBackend();

}

#endif
