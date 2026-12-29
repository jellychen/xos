/**
 * @file xdg-shell.cc
 * @brief Implements stable xdg-shell wire interfaces through version 3.
 */

#include "xdg-shell.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail::XdgShell {
namespace {

/**
 * @brief Forward metadata for proxy objects constructed by the protocol.
 */
extern const wl_interface kSurfaceInterface;
extern const wl_interface kToplevelInterface;
const wl_message          kPositionerRequests[]{
    {                  "destroy",     "", nullptr},
    {                 "set_size",   "ii", nullptr},
    {          "set_anchor_rect", "iiii", nullptr},
    {               "set_anchor",    "u", nullptr},
    {              "set_gravity",    "u", nullptr},
    {"set_constraint_adjustment",    "u", nullptr},
    {               "set_offset",   "ii", nullptr},
    {             "set_reactive",    "3", nullptr},
    {          "set_parent_size",  "3ii", nullptr},
    {     "set_parent_configure",   "3u", nullptr},
};
const wl_interface  kPositionerInterface{"xdg_positioner", 3, 10, kPositionerRequests, 0, nullptr};
const wl_interface* kGrabArgs[]{&wl_seat_interface, nullptr};
const wl_interface* kRepositionArgs[]{&kPositionerInterface, nullptr};
const wl_message    kPopupRequests[]{
    {   "destroy",    "",         nullptr},
    {      "grab",  "ou",       kGrabArgs},
    {"reposition", "3ou", kRepositionArgs},
};
const wl_message kPopupEvents[]{
    {   "configure", "iiii", nullptr},
    {  "popup_done",     "", nullptr},
    {"repositioned",   "3u", nullptr},
};
const wl_interface kPopupInterface{"xdg_popup", 3, 3, kPopupRequests, 3, kPopupEvents};

/**
 * @brief Method metadata for xdg_wm_base v1 in protocol opcode order.
 */
const wl_interface* kPositionerArgs[]{&kPositionerInterface};
const wl_interface* kSurfaceArgs[]{&kSurfaceInterface, &wl_surface_interface};
const wl_message    kShellRequests[]{
    {          "destroy",   "",         nullptr},
    {"create_positioner",  "n", kPositionerArgs},
    {  "get_xdg_surface", "no",    kSurfaceArgs},
    {             "pong",  "u",         nullptr},
};
const wl_message kShellEvents[]{
    {"ping", "u", nullptr}
};

/**
 * @brief Method metadata for xdg_surface v1.
 */
const wl_interface* kToplevelArgs[]{&kToplevelInterface};
const wl_interface* kPopupArgs[]{&kPopupInterface, &kSurfaceInterface, &kPositionerInterface};
const wl_message    kSurfaceRequests[]{
    {            "destroy",     "",       nullptr},
    {       "get_toplevel",    "n", kToplevelArgs},
    {          "get_popup", "n?oo",    kPopupArgs},
    {"set_window_geometry", "iiii",       nullptr},
    {      "ack_configure",    "u",       nullptr},
};
const wl_message kSurfaceEvents[]{
    {"configure", "u", nullptr}
};
const wl_interface kSurfaceInterface{"xdg_surface", 3, 5, kSurfaceRequests, 1, kSurfaceEvents};

/**
 * @brief Method metadata for xdg_toplevel v1.
 */
const wl_interface* kParentArgs[]{&kToplevelInterface};
const wl_interface* kSeatArgs[]{&wl_seat_interface, nullptr, nullptr, nullptr};
const wl_interface* kFullscreenArgs[]{&wl_output_interface};
const wl_message    kToplevelRequests[]{
    {         "destroy",     "",         nullptr},
    {      "set_parent",   "?o",     kParentArgs},
    {       "set_title",    "s",         nullptr},
    {      "set_app_id",    "s",         nullptr},
    {"show_window_menu", "ouii",       kSeatArgs},
    {            "move",   "ou",       kSeatArgs},
    {          "resize",  "ouu",       kSeatArgs},
    {    "set_max_size",   "ii",         nullptr},
    {    "set_min_size",   "ii",         nullptr},
    {   "set_maximized",     "",         nullptr},
    { "unset_maximized",     "",         nullptr},
    {  "set_fullscreen",   "?o", kFullscreenArgs},
    {"unset_fullscreen",     "",         nullptr},
    {   "set_minimized",     "",         nullptr},
};
const wl_message kToplevelEvents[]{
    {"configure", "iia", nullptr},
    {    "close",    "", nullptr}
};
const wl_interface kToplevelInterface{"xdg_toplevel", 3, 14, kToplevelRequests, 2, kToplevelEvents};

/**
 * @brief Configure a reactive positioner aligned with the leading edge of its anchor.
 * @param shell Existing xdg_wm_base proxy supporting version 3.
 * @param placement Client-relative anchor and requested extent.
 * @return Configured owned positioner, or null on failure.
 */
wl_proxy* MakePositioner(wl_proxy* shell, const ToolPopupPlacement& placement) {
    auto* positioner = wl_proxy_marshal_flags(
        shell, 1, &kPositionerInterface, wl_proxy_get_version(shell), 0, nullptr);
    if (!positioner) {
        return nullptr;
    }
    const auto toExtent = [](float value) {
        return static_cast<int>(std::clamp(std::ceil(value), 1.f, 16384.f));
    };
    const auto              anchor       = placement.anchor_.roundOut();
    constexpr std::uint32_t kBottomLeft  = 6;
    constexpr std::uint32_t kBottomRight = 8;
    constexpr std::uint32_t kTopLeft     = 5;
    constexpr std::uint32_t kTopRight    = 7;
    constexpr std::uint32_t kSlide       = 1u | 2u;
    constexpr std::uint32_t kResize      = 16u | 32u;
    constexpr std::uint32_t kFlipX       = 4u;
    constexpr std::uint32_t kFlipY       = 8u;
    wl_proxy_marshal_flags(
        positioner,
        1,
        nullptr,
        3,
        0,
        toExtent(placement.size_.width()),
        toExtent(placement.size_.height()));
    wl_proxy_marshal_flags(
        positioner,
        2,
        nullptr,
        3,
        0,
        anchor.left(),
        anchor.top(),
        std::max(1, anchor.width()),
        std::max(1, anchor.height()));
    const auto edge = placement.beside_ ? (placement.align_right_ ? kTopLeft : kTopRight)
                                        : (placement.align_right_ ? kBottomRight : kBottomLeft);
    wl_proxy_marshal_flags(positioner, 3, nullptr, 3, 0, edge);
    wl_proxy_marshal_flags(
        positioner, 4, nullptr, 3, 0, placement.align_right_ ? kBottomLeft : kBottomRight);
    wl_proxy_marshal_flags(
        positioner, 5, nullptr, 3, 0, kSlide | kResize | (placement.beside_ ? kFlipX : kFlipY));
    wl_proxy_marshal_flags(positioner, 7, nullptr, 3, 0);
    return positioner;
}

}

namespace {

/**
 * @brief XDG decoration wire metadata for optional compositor-owned decorations.
 */
const wl_message kDecorationRequests[]{
    {   "destroy",  "", nullptr},
    {  "set_mode", "u", nullptr},
    {"unset_mode",  "", nullptr},
};
const wl_message kDecorationEvents[]{
    {"configure", "u", nullptr}
};
const wl_interface kDecorationInterface{
    "zxdg_toplevel_decoration_v1",
    1,
    3,
    kDecorationRequests,
    1,
    kDecorationEvents,
};
const wl_interface* kDecorationArgs[]{&kDecorationInterface, &kToplevelInterface};
const wl_message    kDecorationManagerRequests[]{
    {                "destroy",   "",         nullptr},
    {"get_toplevel_decoration", "no", kDecorationArgs},
};

/**
 * @brief Wire metadata for xdg-dialog-v1, including its top-level window argument.
 */
const wl_message kDialogRequests[]{
    {    "destroy", "", nullptr},
    {  "set_modal", "", nullptr},
    {"unset_modal", "", nullptr},
};
const wl_interface kDialogInterface{"xdg_dialog_v1", 1, 3, kDialogRequests, 0, nullptr};

/*
 * Version 1 attaches a toplevel to a fresh data source before start_drag.
 */
const wl_interface* kAttachArgs[]{&kToplevelInterface, nullptr, nullptr};
const wl_message    kDragRequests[]{
    {"destroy",    "",     nullptr},
    { "attach", "oii", kAttachArgs},
};
const wl_interface  kDragInterface{"xdg_toplevel_drag_v1", 1, 2, kDragRequests, 0, nullptr};
const wl_interface* kDragArgs[]{&kDragInterface, &wl_data_source_interface};
const wl_message    kDragManagerRequests[]{
    {              "destroy",   "",   nullptr},
    {"get_xdg_toplevel_drag", "no", kDragArgs},
};

const wl_interface* kDialogArgs[]{&kDialogInterface, &kToplevelInterface};
const wl_message    kDialogManagerRequests[]{
    {       "destroy",   "",     nullptr},
    {"get_xdg_dialog", "no", kDialogArgs},
};

}

/**
 * @brief Protocol metadata for moving a toplevel with a drag source.
 */
const wl_interface
    kDragManagerInterface{"xdg_toplevel_drag_manager_v1", 1, 2, kDragManagerRequests, 0, nullptr};

/**
 * @brief Create the role before start_drag and attach the existing or newly detached window.
 * @param manager Bound toplevel-drag manager.
 * @param source New data source, never used for clipboard ownership.
 * @param toplevel Window that moves with the pointer.
 * @param grip Offset in logical surface units.
 * @return Owned drag object or null on allocation failure.
 */
wl_proxy* AttachDrag(wl_proxy* manager, wl_data_source* source, wl_proxy* toplevel, SkPoint grip) {
    auto* drag = wl_proxy_marshal_flags(manager, 1, &kDragInterface, 1, 0, nullptr, source);
    if (drag) {
        wl_proxy_marshal_flags(
            drag, 1, nullptr, 1, 0, toplevel, int(std::round(grip.x())), int(std::round(grip.y())));
    }
    return drag;
}

/**
 * @brief Published xdg-dialog-v1 manager that can be bound through the registry.
 */
const wl_interface
    kDialogManagerInterface{"xdg_wm_dialog_v1", 1, 2, kDialogManagerRequests, 0, nullptr};

/**
 * @brief Request an optional compositor-side modal hint for an owned toplevel.
 * @param manager Borrowed protocol manager, if advertised.
 * @param toplevel Borrowed top-level window with a parent.
 * @return Owned dialog proxy or null when the hint is unavailable.
 */
wl_proxy* CreateModalDialog(wl_proxy* manager, wl_proxy* toplevel) {
    if (!manager || !toplevel) {
        return nullptr;
    }
    auto* dialog = wl_proxy_marshal_flags(manager, 1, &kDialogInterface, 1, 0, nullptr, toplevel);
    if (dialog) {
        wl_proxy_marshal_flags(dialog, 1, nullptr, 1, 0);
    }
    return dialog;
}

/**
 * @brief Published interface used to bind the optional decoration manager.
 */
const wl_interface kDecorationManagerInterface{
    "zxdg_decoration_manager_v1",
    1,
    2,
    kDecorationManagerRequests,
    0,
    nullptr,
};

/**
 * @brief Request native server-side decoration for the window if offered by the compositor.
 * @param manager Borrowed decoration manager.
 * @param toplevel Native toplevel receiver.
 * @param borderless True to request application-side decorations.
 * @param listener Static listener table for the server decoration mode.
 * @param data Receiver context for configuration events.
 * @return Owned request object or null if unsupported.
 */
wl_proxy* RequestDecoration(
    wl_proxy* manager,
    wl_proxy* toplevel,
    bool      borderless,
    void (**listener)(void),
    void* data) {
    if (!manager) {
        return nullptr;
    }
    auto* decoration =
        wl_proxy_marshal_flags(manager, 1, &kDecorationInterface, 1, 0, nullptr, toplevel);
    if (decoration) {
        wl_proxy_add_listener(decoration, listener, data);
        constexpr std::uint32_t kClientSide = 1;
        constexpr std::uint32_t kServerSide = 2;
        wl_proxy_marshal_flags(
            decoration, 1, nullptr, 1, 0, borderless ? kClientSide : kServerSide);
    }
    return decoration;
}

const wl_interface kShellInterface{"xdg_wm_base", 3, 4, kShellRequests, 1, kShellEvents};

/**
 * @brief Acknowledge an xdg_wm_base ping.
 * @param shell Live shell proxy.
 * @param serial Ping serial.
 */
void Pong(wl_proxy* shell, std::uint32_t serial) {
    wl_proxy_marshal_flags(shell, 3, nullptr, 1, 0, serial);
}

/**
 * @brief Create the xdg_surface for a wl_surface.
 * @param shell Live shell proxy.
 * @param surface Native surface.
 * @return New xdg_surface proxy.
 */
wl_proxy* CreateSurface(wl_proxy* shell, wl_surface* surface) {
    return wl_proxy_marshal_flags(
        shell, 2, &kSurfaceInterface, wl_proxy_get_version(shell), 0, nullptr, surface);
}

/**
 * @brief Create the surface's xdg_toplevel.
 * @param surface Live xdg_surface proxy.
 * @return New xdg_toplevel proxy.
 */
wl_proxy* CreateToplevel(wl_proxy* surface) {
    return wl_proxy_marshal_flags(
        surface, 1, &kToplevelInterface, wl_proxy_get_version(surface), 0, nullptr);
}

/**
 * @brief Attach a window role whose placement and lifetime are owned by the compositor.
 * @param shell Existing shell proxy.
 * @param surface Fresh xdg_surface for the tool.
 * @param parent Mapped parent xdg_surface.
 * @param placement Anchor and size in parent coordinates.
 * @return Owned native popup.
 */
wl_proxy* CreatePopup(
    wl_proxy*                 shell,
    wl_proxy*                 surface,
    wl_proxy*                 parent,
    const ToolPopupPlacement& placement) {
    auto* positioner = MakePositioner(shell, placement);
    if (!positioner) {
        return nullptr;
    }
    auto* popup = wl_proxy_marshal_flags(
        surface,
        2,
        &kPopupInterface,
        wl_proxy_get_version(surface),
        0,
        nullptr,
        parent,
        positioner);
    Destroy(positioner);
    return popup;
}

/**
 * @brief Send replacement placement rules to a currently mapped native popup.
 * @param shell Existing shell proxy.
 * @param popup Live popup to reposition.
 * @param placement New anchor and requested size.
 * @param token Client request identifier.
 * @return True when queued.
 */
bool RepositionPopup(
    wl_proxy*                 shell,
    wl_proxy*                 popup,
    const ToolPopupPlacement& placement,
    std::uint32_t             token) {
    auto* positioner = MakePositioner(shell, placement);
    if (!positioner) {
        return false;
    }
    wl_proxy_marshal_flags(popup, 2, nullptr, 3, 0, positioner, token);
    Destroy(positioner);
    return true;
}

/**
 * @brief Send the wire destructor and release the local proxy.
 * @param proxy Owned proxy, if present.
 */
void Destroy(wl_proxy* proxy) {
    if (proxy) {
        wl_proxy_marshal_flags(proxy, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
}

/**
 * @brief Acknowledge the latest compositor configure transaction.
 * @param surface Live xdg_surface proxy.
 * @param serial Configure serial.
 */
void Acknowledge(wl_proxy* surface, std::uint32_t serial) {
    wl_proxy_marshal_flags(surface, 4, nullptr, 1, 0, serial);
}

/**
 * @brief Set the native owner of a Wayland toplevel.
 * @param toplevel Child xdg_toplevel.
 * @param parent Owner xdg_toplevel.
 */
void SetParent(wl_proxy* toplevel, wl_proxy* parent) {
    wl_proxy_marshal_flags(toplevel, 1, nullptr, 1, 0, parent);
}

/**
 * @brief Set the title visible to the compositor.
 * @param toplevel Live toplevel proxy.
 * @param title NUL-terminated UTF-8 title.
 */
void SetTitle(wl_proxy* toplevel, const char* title) {
    wl_proxy_marshal_flags(toplevel, 2, nullptr, 1, 0, title);
}

/**
 * @brief Set the compositor's application identity.
 * @param toplevel Live toplevel proxy.
 * @param appId NUL-terminated app ID.
 */
void SetAppId(wl_proxy* toplevel, const char* appId) {
    wl_proxy_marshal_flags(toplevel, 3, nullptr, 1, 0, appId);
}

/**
 * @brief Set both toplevel size limits in logical surface coordinates.
 * @param toplevel Existing native window role.
 * @param minWidth Minimum width, zero for default.
 * @param minHeight Minimum height, zero for default.
 * @param maxWidth Maximum width, zero for default.
 * @param maxHeight Maximum height, zero for default.
 */
void SetSizeLimits(wl_proxy* toplevel, int minWidth, int minHeight, int maxWidth, int maxHeight) {
    wl_proxy_marshal_flags(toplevel, 7, nullptr, 1, 0, maxWidth, maxHeight);
    wl_proxy_marshal_flags(toplevel, 8, nullptr, 1, 0, minWidth, minHeight);
}

/**
 * @brief Send a native xdg_toplevel move request during a compositor input grab.
 * @param toplevel Window to move.
 * @param seat Input seat for the native event.
 * @param serial Active pointer-press serial.
 */
void Move(wl_proxy* toplevel, wl_seat* seat, std::uint32_t serial) {
    wl_proxy_marshal_flags(toplevel, 5, nullptr, 1, 0, seat, serial);
}

/**
 * @brief Hand a selected edge or corner to the compositor's interactive resize operation.
 * @param toplevel Window role to resize.
 * @param seat Pointer seat which owns the grab.
 * @param serial Compositor input serial for the current press.
 * @param edges Wire mask of the requested edge or corner.
 */
void Resize(wl_proxy* toplevel, wl_seat* seat, std::uint32_t serial, std::uint32_t edges) {
    wl_proxy_marshal_flags(toplevel, 6, nullptr, 1, 0, seat, serial, edges);
}

/**
 * @brief Send xdg_toplevel.set_maximized or unset_maximized.
 * @param toplevel Target window role.
 * @param maximized True to maximize.
 */
void Maximize(wl_proxy* toplevel, bool maximized) {
    wl_proxy_marshal_flags(toplevel, maximized ? 9 : 10, nullptr, 1, 0);
}

/**
 * @brief Send xdg_toplevel.set_minimized to the compositor.
 * @param toplevel Target window role.
 */
void Minimize(wl_proxy* toplevel) {
    wl_proxy_marshal_flags(toplevel, 13, nullptr, 1, 0);
}

}
