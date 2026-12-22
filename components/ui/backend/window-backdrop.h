/**
 * @file window-backdrop.h
 * @brief Selects a native desktop window background material by its intended use.
 */

#ifndef NXR_UI_BACKEND_WINDOW_BACKDROP_H
#define NXR_UI_BACKEND_WINDOW_BACKDROP_H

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
    /** Native frosted glass, independent of the window's role. */
    GLASS,
};

/** Native facility used by this particular window, independent of its Skia renderer. */
enum class WindowBackdropProvider { NONE, APPKIT, DWM, X11_KDE, WAYLAND_EXT, WAYLAND_KDE,
                                    APPKIT_LIQUID_GLASS, WIN32_ACCENT };

/** Client tint over an installed GLASS material. Alpha controls coverage, not blur radius. */
struct WindowGlassOptions {
    bool enabled_ = true;
    std::optional<SkColor> tint_;
    std::optional<SkColor> inactive_tint_;
    bool operator==(const WindowGlassOptions&) const = default;
};

/** Native installation status. Desktops may reduce transparency after accepting a request. */
struct WindowBackdropState {
    WindowBackdrop requested_ = WindowBackdrop::NONE;
    WindowBackdrop effective_ = WindowBackdrop::NONE;
    WindowBackdropProvider provider_ = WindowBackdropProvider::NONE;
    bool transparent_ = false;
    bool suppressed_ = false;

    [[nodiscard]] constexpr bool IsFallback() const noexcept {
        return requested_ != WindowBackdrop::NONE && effective_ == WindowBackdrop::NONE;
    }
};

[[nodiscard]] constexpr bool IsValidWindowBackdrop(WindowBackdrop role) noexcept {
    return role >= WindowBackdrop::NONE && role <= WindowBackdrop::GLASS;
}

[[nodiscard]] constexpr std::optional<WindowBackdrop> ParseWindowBackdrop(
    std::string_view role) noexcept {
    if (role == "none") return WindowBackdrop::NONE;
    if (role == "window") return WindowBackdrop::WINDOW;
    if (role == "sidebar") return WindowBackdrop::SIDEBAR;
    if (role == "transient") return WindowBackdrop::TRANSIENT;
    if (role == "glass") return WindowBackdrop::GLASS;
    if (role == "tabbed") return WindowBackdrop::TABBED;
    return std::nullopt;
}

}

#endif
