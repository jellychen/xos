/**
 * @file window-options.h
 * @brief Sets initial native window properties.
 */

#ifndef NXR_UI_BACKEND_WINDOW_OPTIONS_H
#define NXR_UI_BACKEND_WINDOW_OPTIONS_H

#include "backend-kind.h"
#include "render-mode.h"
#include "tool-popup-placement.h"
#include "window-backdrop.h"
#include "window-anchor.h"
#include "window-role.h"
#include "win32-gpu-backend.h"

#include <memory>
#include <optional>
#include <string>

namespace XOS::UI {

class Window;

/**
 * @brief Describes a top-level desktop window.
 */
struct WindowOptions {
    /**
     * @brief UTF-8 title displayed by the window system.
     */
    std::string title_ = "NXR UI";

    /**
     * @brief Initial logical client width between 1 and 16384.
     */
    int width_ = 800;

    /**
     * @brief Initial logical client height between 1 and 16384.
     */
    int height_ = 600;

    /**
     * @brief Whether the user can resize the frame.
     */
    bool resizable_ = true;

    /**
     * @brief Whether to pace repaints using the display.
     */
    bool vsync_ = true;

    /**
     * @brief Request removal of the native title bar and decorations.
     */
    bool borderless_ = false;

    /**
     * @brief Use a borderless per-pixel transparent window.
     * @details Win32 layered bitmaps pass zero-alpha pixels through for hit testing.
     * Win32 GPU composition uses the window region for hit testing.
     */
    bool layered_ = false;

    /**
     * @brief Storage shared by SetRole and existing designated initializers.
     * @details Modal dialogs and anchored popups always resolve to the tool role.
     */
    bool tool_window_ = false;

    /**
     * @brief Open the window in the platform's elevated stacking level when supported.
     */
    bool always_on_top_ = false;

    /**
     * @brief Permit interactive dragging from the system frame or a custom drag region.
     * @details Wayland window-manager gestures and server-side title bars follow compositor policy.
     */
    bool draggable_ = true;

    /**
     * @brief Whether user-initiated close requests are accepted by default.
     */
    bool closable_ = true;

    /**
     * @brief Allow minimizing independently of closing and resizing.
     */
    bool minimizable_ = true;

    /**
     * @brief Maximizing also requires a resizable window.
     */
    bool maximizable_ = true;

    /**
     * @brief Minimum logical client width, or zero for the platform default.
     */
    int min_width_ = 0;

    /**
     * @brief Minimum logical client height, or zero for the platform default.
     */
    int min_height_ = 0;

    /**
     * @brief Maximum logical client width, or zero for no application limit.
     */
    int max_width_ = 0;

    /**
     * @brief Maximum logical client height, or zero for no application limit.
     */
    int max_height_ = 0;

    /**
     * @brief Restrict input in the owner and its other dependent windows until this window closes.
     * @details An owner is required. Nested dialogs can use the current modal window as owner.
     */
    bool modal_ = false;

    /**
     * @brief Optional owner in the same application. The new window closes with this owner.
     */
    std::shared_ptr<Window> owner_ = {};

    /**
     * @brief Requested Skia rendering backend for this window.
     */
    RenderMode render_mode_ = RenderMode::GPU;

    /**
     * @brief Optional anchor for a nonactivating borderless tool window with a live owner.
     */
    std::optional<ToolPopupPlacement> popup_placement_ = {};

    /**
     * @brief Native backdrop exposed through transparent regions of the Skia client area.
     * @details Each backend chooses its own material. Unsupported configurations use their
     * ordinary background. Win32 gives an explicitly layered window priority.
     */
    WindowBackdrop backdrop_ = WindowBackdrop::NONE;

    /**
     * @brief Let custom content extend into the title bar while AppKit retains its window controls.
     * @details macOS only. Applies to titled windows. The caller reserves space for the native
     *          buttons when laying out an interactive title region.
     */
    bool extend_content_into_titlebar_ = false;

    /**
     * @brief Hide standard AppKit buttons when a full-size client supplies its own close action.
     * @details Only honored for non-resizable modal windows with an extended title bar.
     */
    bool hide_titlebar_buttons_ = false;

    /**
     * @brief Order an AppKit window behind other applications without requesting keyboard focus.
     * @details Only affects initial presentation. User activation remains available afterwards.
     */
    bool show_in_background_ = false;

    /**
     * @brief Show above the current window without interrupting an active pointer grab.
     */
    bool show_without_activation_ = false;

    /**
     * @brief Preferred AppKit control center measured in points from the client top.
     * @details Zero preserves system placement. Applies to extended windows with native controls.
     */
    float titlebar_button_center_ = 0;

    /**
     * @brief Extend the native Mac title bar or supply a client frame on Windows and Linux.
     */
    bool custom_title_bar_ = false;

    /**
     * @brief Reserve the custom title bar for client input until an explicit BeginMove.
     * @details Win32, X11 and Wayland already use client decorations in this mode.
     * On AppKit an extended title bar otherwise permits server-side window dragging.
     */
    bool client_drag_regions_only_ = false;

    /**
     * @brief Initial position of the outer frame, excluding taskbars and docks.
     */
    std::optional<WindowAnchor> anchor_;

    /**
     * @brief False for mouse-operated palettes that must leave keyboard focus with the editor.
     */
    bool focusable_ = true;

    /**
     * @brief Restrict a Win32 GPU window to one API. Empty tries all compiled candidates.
     * @details An unavailable selection falls back to CPU. Other platforms ignore this field.
     */
    std::optional<Win32GpuBackend> win32_gpu_;

    /**
     * @brief Match AppKit and Win32 decorations to a fixed client palette.
     * @details Empty follows the desktop. Server decorations on Linux belong to the compositor.
     */
    std::optional<bool> frame_dark_;

    /**
     * @brief Choose the desktop role before opening a native window.
     * @param role Normal application window or auxiliary tool window.
     * @return These options for chained configuration.
     */
    WindowOptions& SetRole(WindowRole role) noexcept {
        tool_window_ = role == WindowRole::TOOL;
        return *this;
    }

    /**
     * @brief Resolve the native shell role independently of input activation.
     * @return Tool for dialogs, anchored popups and explicit utility windows.
     */
    [[nodiscard]] WindowRole GetRole() const noexcept {
        return tool_window_ || modal_ || popup_placement_ ? WindowRole::TOOL : WindowRole::NORMAL;
    }

    /**
     * @brief Resolve on a copy after backend selection. Unsupported combinations fail atomically.
     * @param backend Backend.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool ResolveTitleBar(BackendKind backend) noexcept {
        if (!custom_title_bar_) {
            return true;
        }
        if (popup_placement_ || (layered_ && backend != BackendKind::WINDOWS) || tool_window_ ||
            hide_titlebar_buttons_) {
            return false;
        }
        switch (backend) {
        case BackendKind::APPKIT:
            borderless_                   = false;
            extend_content_into_titlebar_ = true;
            return true;
        case BackendKind::WINDOWS:
        case BackendKind::X11:
        case BackendKind::WAYLAND:
            borderless_                   = true;
            extend_content_into_titlebar_ = false;
            return true;
        default: return false;
        }
    }
};

}

#endif
