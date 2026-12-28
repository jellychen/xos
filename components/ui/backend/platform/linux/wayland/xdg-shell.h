/**
 * @file xdg-shell.h
 * @brief Declares the Wayland xdg-shell v1 messages used by desktop windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_XDG_SHELL_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_XDG_SHELL_H

#include "backend/tool-popup-placement.h"

#include <wayland-client.h>

#include <cstdint>

namespace XOS::UI::Detail::XdgShell {

/**
 * @brief Optional native server-side decoration manager interface.
 */
extern const wl_interface kDecorationManagerInterface;

/**
 * @brief Optional manager for compositor-side dialog hints.
 */
extern const wl_interface kDialogManagerInterface;

/**
 * @brief Optional xdg-toplevel-drag-v1 factory advertised by desktop compositors.
 */
extern const wl_interface kDragManagerInterface;

/**
 * @brief Attach a window before starting a data device drag.
 * @param manager Bound drag manager.
 * @param source Unused data source.
 * @param toplevel Native window being moved.
 * @param grip Press offset from the top left in surface units.
 * @return Owned drag proxy or null on allocation failure.
 */
[[nodiscard]] wl_proxy* AttachDrag(
    wl_proxy* manager, wl_data_source* source, wl_proxy* toplevel, SkPoint grip);

/**
 * @brief Attach a modal hint to an already parented top-level window.
 * @param manager Borrowed dialog manager, or null on older compositors.
 * @param toplevel Borrowed xdg_toplevel with an owner.
 * @return Owned modal dialog proxy or null when the compositor does not offer the protocol.
 */
[[nodiscard]] wl_proxy* CreateModalDialog(wl_proxy* manager, wl_proxy* toplevel);

/**
 * @brief Ask a compositor offering xdg-decoration to draw native window controls.
 * @param manager Borrowed decoration manager.
 * @param toplevel Existing native toplevel proxy.
 * @param borderless True for client-side decorations drawn by the application.
 * @param listener Pointer to the static native decoration listener table.
 * @param data Borrowed listener context for this toplevel.
 * @return Owned toplevel-decoration proxy, or null when unavailable.
 */
[[nodiscard]] wl_proxy* RequestDecoration(
    wl_proxy* manager,
    wl_proxy* toplevel,
    bool      borderless,
    void (**listener)(void),
    void* data);

/**
 * @brief Interface metadata for binding the xdg_wm_base global.
 */
extern const wl_interface kShellInterface;

/**
 * @brief Reply to a compositor liveness check.
 * @param shell Existing xdg_wm_base proxy.
 * @param serial Ping serial.
 */
void Pong(wl_proxy* shell, std::uint32_t serial);

/**
 * @brief Assign the xdg_surface role to a wl_surface.
 * @param shell Existing xdg_wm_base proxy.
 * @param surface Native Wayland surface.
 * @return Owned xdg_surface proxy or null.
 */
[[nodiscard]] wl_proxy* CreateSurface(wl_proxy* shell, wl_surface* surface);

/**
 * @brief Assign the xdg_toplevel role to an xdg_surface.
 * @param surface Existing xdg_surface proxy.
 * @return Owned xdg_toplevel proxy or null.
 */
[[nodiscard]] wl_proxy* CreateToplevel(wl_proxy* surface);

/**
 * @brief Create a non-grabbing popup with a compositor-positioned tool surface.
 * @param shell Existing xdg_wm_base.
 * @param surface Child xdg_surface.
 * @param parent Mapped owner xdg_surface.
 * @param placement Owner-relative anchor and size.
 * @return Owned xdg_popup proxy or null.
 */
[[nodiscard]] wl_proxy* CreatePopup(
    wl_proxy*                 shell,
    wl_proxy*                 surface,
    wl_proxy*                 parent,
    const ToolPopupPlacement& placement);

/**
 * @brief Apply a new positioner to a mapped xdg_popup.
 * @param shell Existing xdg_wm_base.
 * @param popup Existing xdg_popup.
 * @param placement Owner-relative anchor and size.
 * @param token Client request identifier.
 * @return True when the compositor request was sent.
 */
bool RepositionPopup(
    wl_proxy*                 shell,
    wl_proxy*                 popup,
    const ToolPopupPlacement& placement,
    std::uint32_t             token);

/**
 * @brief Destroy a shell, surface or toplevel proxy through its wire destructor.
 * @param proxy Owned xdg-shell proxy.
 */
void Destroy(wl_proxy* proxy);

/**
 * @brief Acknowledge the xdg_surface configure before committing new pixels.
 * @param surface Existing xdg_surface proxy.
 * @param serial Configure serial.
 */
void Acknowledge(wl_proxy* surface, std::uint32_t serial);

/**
 * @brief Set the native transient owner before mapping a toplevel.
 * @param toplevel Child xdg_toplevel proxy.
 * @param parent Owner xdg_toplevel proxy.
 */
void SetParent(wl_proxy* toplevel, wl_proxy* parent);

/**
 * @brief Set the toplevel window title.
 * @param toplevel Existing xdg_toplevel proxy.
 * @param title NUL-terminated UTF-8 title.
 */
void SetTitle(wl_proxy* toplevel, const char* title);

/**
 * @brief Set the app ID used by the compositor to group windows.
 * @param toplevel Existing xdg_toplevel proxy.
 * @param appId NUL-terminated application ID.
 */
void SetAppId(wl_proxy* toplevel, const char* appId);

/**
 * @brief Send minimum and maximum client extents to xdg-shell.
 * @param toplevel Native toplevel proxy.
 * @param minWidth Minimum width in logical pixels, zero for default.
 * @param minHeight Minimum height in logical pixels, zero for default.
 * @param maxWidth Maximum width in logical pixels, zero for default.
 * @param maxHeight Maximum height in logical pixels, zero for default.
 */
void SetSizeLimits(wl_proxy* toplevel, int minWidth, int minHeight, int maxWidth, int maxHeight);

/**
 * @brief Delegate an interactive move to the compositor.
 * @param toplevel Native toplevel proxy.
 * @param seat Seat owning the primary-button implicit grab.
 * @param serial Input serial for the press that began the grab.
 */
void Move(wl_proxy* toplevel, wl_seat* seat, std::uint32_t serial);

/**
 * @brief Begin interactive resizing for an application-decorated Wayland window.
 * @param toplevel Window to resize.
 * @param seat Pointer seat that began the resize.
 * @param serial Native press serial.
 * @param edges xdg_toplevel resize edge mask.
 */
void Resize(wl_proxy* toplevel, wl_seat* seat, std::uint32_t serial, std::uint32_t edges);

/**
 * @brief Set or clear the maximized request for a native toplevel.
 * @param toplevel Target window role.
 * @param maximized True to maximize, false to request the normal size.
 */
void Maximize(wl_proxy* toplevel, bool maximized);

/**
 * @brief Request minimization through the compositor.
 * @param toplevel Target window role.
 */
void Minimize(wl_proxy* toplevel);

}

#endif
