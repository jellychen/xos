/** Optional Wayland desktop blur, shared by the CPU, EGL and Vulkan presenters. */
#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_BACKGROUND_EFFECT_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_BACKGROUND_EFFECT_H

#include "backend/window-backdrop.h"

#include <wayland-client.h>
#include <cstdint>
#include <string_view>

namespace XOS::UI::Detail {

/** Registry lifetime is bounded by the wl_display. Per-surface objects belong to windows. */
class WaylandBackgroundEffects {
public:
    WaylandBackgroundEffects(void* owner, void (*changed)(void*)) noexcept
        : owner_(owner), changed_(changed) {}
    WaylandBackgroundEffects(const WaylandBackgroundEffects&) = delete;
    WaylandBackgroundEffects& operator=(const WaylandBackgroundEffects&) = delete;
    void Bind(wl_registry* registry, std::uint32_t id, std::string_view name);
    void Remove(std::uint32_t id);
    void Close() noexcept;

    [[nodiscard]] WindowBackdropProvider Provider() const noexcept;
    [[nodiscard]] wl_proxy* Create(wl_compositor* compositor, wl_surface* surface) const;
    void Release(wl_surface* surface, wl_proxy* effect, WindowBackdropProvider provider) const noexcept;

private:
    static void OnCapabilities(void* data, wl_proxy* manager, std::uint32_t flags);
    void* owner_;
    void (*changed_)(void*);
    wl_proxy* ext_ = nullptr;
    wl_proxy* kde_ = nullptr;
    std::uint32_t ext_id_ = 0;
    std::uint32_t kde_id_ = 0;
    bool blur_ = false;
};

}

#endif
