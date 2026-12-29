/**
 * @file wayland-drag.cc
 * @brief Keep a window drag inside the client while the compositor routes surface coordinates.
 */

#include "wayland-clipboard.h"
#include "xdg-shell.h"

#include <unistd.h>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Bind only the first advertised toplevel-drag factory.
 * @param registry Live display registry.
 * @param id Registry name used for removal.
 */
void WaylandClipboard::BindDragManager(wl_registry* registry, std::uint32_t id) {
    if (!drag_manager_) {
        drag_manager_ = static_cast<wl_proxy*>(
            wl_registry_bind(registry, id, &XdgShell::kDragManagerInterface, 1));
        drag_manager_id_ = id;
    }
}

/**
 * @brief A version 3 device reports physical release separately from cancellation.
 * @return Whether an attached window can follow the pointer.
 */
bool WaylandClipboard::CanCarryWindow() const noexcept {
    return drag_manager_ && device_ && wl_data_device_get_version(device_) >= 3;
}

/**
 * @brief Start a local surface drag using the serial that owns the implicit grab.
 * @param origin Original pointer surface.
 * @param serial Live button-down serial.
 * @param toplevel Window to carry, or null on compositors without the extension.
 * @param grip Press offset in logical points.
 * @param handler Observer transferred to the data source on success.
 * @return False if the application should retain ordinary pointer handling.
 */
bool WaylandClipboard::BeginDrag(
    wl_surface*                origin,
    std::uint32_t              serial,
    wl_proxy*                  toplevel,
    SkPoint                    grip,
    Window::SurfaceDragHandler handler) {
    if (!device_ || !origin || !serial || !handler || local_source_ ||
        wl_data_device_get_version(device_) < 3 || (toplevel && !CanCarryWindow())) {
        return false;
    }
    auto* source = wl_data_device_manager_create_data_source(manager_);
    if (!source) {
        return false;
    }

    /*
     * No document bytes leave the process. Only our data device reports
     * receiving windows, and the caller revalidates the destination on drop.
     */
    static const wl_data_source_listener listener = [] {
        wl_data_source_listener hooks{};
        hooks.target             = [](void*, wl_data_source*, const char*) {};
        hooks.send               = [](void*, wl_data_source*, const char*, int fd) { close(fd); };
        hooks.action             = [](void*, wl_data_source*, std::uint32_t) {};
        hooks.dnd_drop_performed = [](void* data, wl_data_source*) {
            static_cast<WaylandClipboard*>(data)->FinishDrag(Window::SurfaceDragPhase::DROP);
        };
        hooks.cancelled = [](void* data, wl_data_source* local) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            self.FinishDrag(Window::SurfaceDragPhase::CANCEL);
            self.local_source_ = nullptr;
            wl_data_source_destroy(local);
        };
        hooks.dnd_finished = hooks.cancelled;
        return hooks;
    }();
    if (wl_data_source_add_listener(source, &listener, this) != 0) {
        wl_data_source_destroy(source);
        return false;
    }
    if (toplevel) {
        drag_role_ = XdgShell::AttachDrag(drag_manager_, source, toplevel, grip);
        if (!drag_role_) {
            wl_data_source_destroy(source);
            return false;
        }
    }
    local_source_  = source;
    local_handler_ = std::move(handler);
    wl_data_source_offer(source, "application/x-xos-local-drag");
    wl_data_source_set_actions(source, WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
    wl_data_device_start_drag(device_, source, origin, nullptr, serial);
    return true;
}

/**
 * @brief End the attached role once the compositor has released its grab.
 * @param phase First terminal event from the compositor.
 */
void WaylandClipboard::FinishDrag(Window::SurfaceDragPhase phase) {
    if (drag_role_) {
        wl_proxy_marshal_flags(drag_role_, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
        drag_role_ = nullptr;
    }
    if (auto handler = std::exchange(local_handler_, {})) {
        handler(phase, drag_window_, drag_point_);
    }
}

}
