/**
 * @file window-backdrop.h
 * @brief Selects a native desktop window background material by its intended use.
 */

#ifndef NXR_UI_BACKEND_WINDOW_BACKDROP_H
#define NXR_UI_BACKEND_WINDOW_BACKDROP_H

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
};

/** Native facility used by this particular window, independent of its Skia renderer. */
enum class WindowBackdropProvider { NONE, APPKIT, DWM, X11_KDE, WAYLAND_EXT, WAYLAND_KDE };

/** Native installation status. Desktops may reduce transparency after accepting a request. */
struct WindowBackdropState {
    WindowBackdrop requested_ = WindowBackdrop::NONE;
    WindowBackdrop effective_ = WindowBackdrop::NONE;
    WindowBackdropProvider provider_ = WindowBackdropProvider::NONE;
    bool transparent_ = false;

    [[nodiscard]] constexpr bool IsFallback() const noexcept {
        return requested_ != WindowBackdrop::NONE && effective_ == WindowBackdrop::NONE;
    }
};

[[nodiscard]] constexpr bool IsValidWindowBackdrop(WindowBackdrop role) noexcept {
    return role >= WindowBackdrop::NONE && role <= WindowBackdrop::TABBED;
}

[[nodiscard]] constexpr std::optional<WindowBackdrop> ParseWindowBackdrop(
    std::string_view role) noexcept {
    if (role == "none") return WindowBackdrop::NONE;
    if (role == "window") return WindowBackdrop::WINDOW;
    if (role == "sidebar") return WindowBackdrop::SIDEBAR;
    if (role == "transient") return WindowBackdrop::TRANSIENT;
    if (role == "tabbed") return WindowBackdrop::TABBED;
    return std::nullopt;
}

}

#endif
