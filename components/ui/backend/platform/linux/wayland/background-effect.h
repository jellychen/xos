/**
 * @file background-effect.h
 * @brief Optional Wayland desktop blur, shared by the CPU, EGL and Vulkan presenters.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_BACKGROUND_EFFECT_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_BACKGROUND_EFFECT_H

#include "../../../window-backdrop.h"

#include <wayland-client.h>
#include <cstdint>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Registry lifetime is bounded by the wl_display. Per-surface objects belong to windows.
 */
class WaylandBackgroundEffects {
public:

    /**
     * @brief Initialize the wayland background effects.
     * @param owner Owner associated with the operation.
     * @param changed Whether the previous state changed.
     */
    WaylandBackgroundEffects(void* owner, void (*changed)(void*)) noexcept
        : owner_(owner), changed_(changed) {
    }

    /**
     * @brief Prevent copying of the wayland background effects instance.
     */
    WaylandBackgroundEffects(const WaylandBackgroundEffects&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    WaylandBackgroundEffects& operator=(const WaylandBackgroundEffects&) = delete;

    /**
     * @brief Bind the effect manager advertised by the compositor.
     * @param registry Registry.
     * @param id Stable identifier for the target.
     * @param name Binding scope to apply.
     */
    void Bind(wl_registry* registry, std::uint32_t id, std::string_view name);

    /**
     * @brief Release the manager when its registry global disappears.
     * @param id Stable identifier for the target.
     */
    void Remove(std::uint32_t id);

    /**
     * @brief Release all compositor objects retained by the effect manager.
     */
    void Close() noexcept;

    /**
     * @brief Identify the active compositor effect implementation.
     * @return Backdrop mechanism supplied by the compositor.
     */
    [[nodiscard]] WindowBackdropProvider Provider() const noexcept;

    /**
     * @brief Create a surface effect using the advertised compositor capabilities.
     * @param compositor Compositor.
     * @param surface Native or rendering surface.
     * @return Effect object, or null if the compositor cannot create one.
     */
    [[nodiscard]] wl_proxy* Create(wl_compositor* compositor, wl_surface* surface) const;

    /**
     * @brief Release a reference and retire the object when its last owner leaves.
     * @param surface Native or rendering surface.
     * @param effect Native effect selected for the operation.
     * @param provider Provider.
     */
    void Release(wl_surface* surface, wl_proxy* effect, WindowBackdropProvider provider)
        const noexcept;

private:

    /**
     * @brief Record compositor support for optional surface effects.
     * @param data Data supplied by the caller.
     * @param manager Manager.
     * @param flags Options combined as a bit mask.
     */
    static void OnCapabilities(void* data, wl_proxy* manager, std::uint32_t flags);

    /**
     * @brief Parent object responsible for this instance and its lifecycle.
     */
    void* owner_;

    /**
     * @brief Callback notifying the connection owner when compositor blur capabilities change.
     */
    void (*changed_)(void*);

    /**
     * @brief Ext used by the background effect.
     */
    wl_proxy* ext_ = nullptr;

    /**
     * @brief Kde used by the background effect.
     */
    wl_proxy* kde_ = nullptr;

    /**
     * @brief Registry name of the standard effect manager.
     */
    std::uint32_t ext_id_ = 0;

    /**
     * @brief Registry name of the KDE blur manager.
     */
    std::uint32_t kde_id_ = 0;

    /**
     * @brief Whether the compositor currently supports background blur.
     */
    bool blur_ = false;
};

}

#endif
