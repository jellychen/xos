/**
 * @file application.cc
 * @brief Chooses the native Linux desktop connection.
 */

#include "backends.h"

#include <cstdlib>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Open the explicitly requested session or detect the current Linux desktop.
 * @param kind Requested backend.
 * @return Connected native backend or null if no eligible display is available.
 */
std::unique_ptr<DesktopBackend> CreateDesktopBackend(BackendKind kind) {
    switch (kind) {
    case BackendKind::X11:       return CreateX11Backend();
    case BackendKind::WAYLAND:   return CreateWaylandBackend();
    case BackendKind::AUTOMATIC: {
        const auto* session = std::getenv("XDG_SESSION_TYPE");
        if (std::getenv("WAYLAND_DISPLAY") || std::getenv("WAYLAND_SOCKET") ||
            (session && std::string_view(session) == "wayland")) {
            if (auto backend = CreateWaylandBackend()) {
                return backend;
            }
        }
        return CreateX11Backend();
    }
    default: return {};
    }
}

}
