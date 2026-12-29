/**
 * @file window-backdrop.h
 * @brief Selects a native desktop window background material by its intended use.
 */

#ifndef NXR_UI_BACKEND_WINDOW_BACKDROP_H
#define NXR_UI_BACKEND_WINDOW_BACKDROP_H

#include "window-glass-options.h"
#include "include/core/SkColor.h"
#include <optional>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Requests a system material, allowing the desktop to apply its own colors and effects.
 */
enum class WindowBackdrop {
    /**
     * @brief Use the ordinary client background.
     */
    NONE,

    /**
     * @brief Use the default material for a persistent window.
     */
    WINDOW,

    /**
     * @brief Use a sidebar material or the platform's alternative persistent material.
     */
    SIDEBAR,

    /**
     * @brief Use the platform's material for transient UI.
     */
    TRANSIENT,

    /**
     * @brief Use the material intended for a window with tabs when available.
     */
    TABBED,

    /**
     * @brief Native frosted glass, independent of the window's role.
     */
    GLASS,
};

/**
 * @brief Native facility used by this particular window, independent of its Skia renderer.
 */
enum class WindowBackdropProvider {
    /**
     * @brief None window backdrop provider for the window backdrop.
     */
    NONE,

    /**
     * @brief Appkit window backdrop provider for the window backdrop.
     */
    APPKIT,

    /**
     * @brief Dwm window backdrop provider for the window backdrop.
     */
    DWM,

    /**
     * @brief Request compositor blur through the X11 KDE property.
     */
    X11_KDE,

    /**
     * @brief Wayland ext window backdrop provider for the window backdrop.
     */
    WAYLAND_EXT,

    /**
     * @brief Request a blurred surface through the KDE Wayland protocol.
     */
    WAYLAND_KDE,

    /**
     * @brief Use the native macOS liquid glass material.
     */
    APPKIT_LIQUID_GLASS,

    /**
     * @brief Request the Windows accent policy for the client area.
     */
    WIN32_ACCENT
};

/**
 * @brief Native installation status. Desktops may reduce transparency after accepting a request.
 */
struct WindowBackdropState {
    /**
     * @brief Original material requested by the application.
     */
    WindowBackdrop requested_ = WindowBackdrop::NONE;

    /**
     * @brief Material selected after checking system capabilities.
     */
    WindowBackdrop effective_ = WindowBackdrop::NONE;

    /**
     * @brief Native mechanism responsible for the selected material.
     */
    WindowBackdropProvider provider_ = WindowBackdropProvider::NONE;

    /**
     * @brief Whether the renderer must preserve client alpha.
     */
    bool transparent_ = false;

    /**
     * @brief Whether policy or system appearance disabled the requested effect.
     */
    bool suppressed_ = false;

    /**
     * @brief Check whether a requested material is unavailable on the current surface.
     * @return True when a requested material is unavailable on the current surface.
     */
    [[nodiscard]] constexpr bool IsFallback() const noexcept {
        return requested_ != WindowBackdrop::NONE && effective_ == WindowBackdrop::NONE;
    }
};

/**
 * @brief Check whether the requested material belongs to the supported enumeration.
 * @param role Semantic role exposed to the platform.
 * @return True when the requested material belongs to the supported enumeration.
 */
[[nodiscard]] constexpr bool IsValidWindowBackdrop(WindowBackdrop role) noexcept {
    return role >= WindowBackdrop::NONE && role <= WindowBackdrop::GLASS;
}

/**
 * @brief Decode the declarative window material token.
 * @param role Semantic role exposed to the platform.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] constexpr std::optional<WindowBackdrop> ParseWindowBackdrop(
    std::string_view role) noexcept {
    if (role == "none") {
        return WindowBackdrop::NONE;
    }
    if (role == "window") {
        return WindowBackdrop::WINDOW;
    }
    if (role == "sidebar") {
        return WindowBackdrop::SIDEBAR;
    }
    if (role == "transient") {
        return WindowBackdrop::TRANSIENT;
    }
    if (role == "glass") {
        return WindowBackdrop::GLASS;
    }
    if (role == "tabbed") {
        return WindowBackdrop::TABBED;
    }
    return std::nullopt;
}

}

#endif
