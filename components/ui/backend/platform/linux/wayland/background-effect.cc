/**
 * @file background-effect.cc
 * @brief Wire definitions for ext-background-effect-v1 and KDE blur v1.
 */

#include "background-effect.h"

#include <utility>

namespace XOS::UI::Detail {
namespace {
constexpr wl_message kDestroy{"destroy", "", nullptr};
const wl_interface*  kRegionArgs[]{&wl_region_interface};
const wl_message     kEffectRequests[]{
    kDestroy,
    {"set_blur_region", "?o", kRegionArgs}
};
const wl_interface  kEffect{"ext_background_effect_surface_v1", 1, 2, kEffectRequests, 0, nullptr};
const wl_interface* kEffectArgs[]{&kEffect, &wl_surface_interface};
const wl_message    kExtRequests[]{
    kDestroy,
    {"get_background_effect", "no", kEffectArgs}
};
constexpr wl_message kExtEvents[]{
    {"capabilities", "u", nullptr}
};
const wl_interface kExt{"ext_background_effect_manager_v1", 1, 2, kExtRequests, 1, kExtEvents};

const wl_message kBlurRequests[]{
    {    "commit",   "",     nullptr},
    {"set_region", "?o", kRegionArgs},
    {   "release",   "",     nullptr}
};
const wl_interface  kBlur{"org_kde_kwin_blur", 1, 3, kBlurRequests, 0, nullptr};
const wl_interface* kBlurArgs[]{&kBlur, &wl_surface_interface};
const wl_message    kKdeRequests[]{
    {"create", "no",     kBlurArgs},
    { "unset",  "o", &kBlurArgs[1]}
};
const wl_interface kKde{"org_kde_kwin_blur_manager", 1, 2, kKdeRequests, 0, nullptr};

/**
 * @brief Release native resources associated with the surface.
 * @param proxy Proxy.
 * @param opcode Opcode.
 */
void Destroy(wl_proxy* proxy, std::uint32_t opcode = 0) noexcept {
    if (proxy) {
        wl_proxy_marshal_flags(proxy, opcode, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
}
}

/**
 * @brief Bind the effect manager advertised by the compositor.
 * @param registry Registry.
 * @param id Stable identifier for the target.
 * @param name Binding scope to apply.
 */
void WaylandBackgroundEffects::Bind(
    wl_registry*     registry,
    std::uint32_t    id,
    std::string_view name) {
    if (name == kExt.name && !ext_) {
        ext_ = static_cast<wl_proxy*>(wl_registry_bind(registry, id, &kExt, 1));
        static void (*listener[])(void) = {reinterpret_cast<void (*)(void)>(OnCapabilities)};
        if (ext_ && wl_proxy_add_listener(ext_, listener, this) < 0) {
            Destroy(std::exchange(ext_, nullptr));
        }
        if (ext_) {
            ext_id_ = id;
        }
    } else if (name == kKde.name && !kde_) {
        kde_ = static_cast<wl_proxy*>(wl_registry_bind(registry, id, &kKde, 1));
        if (kde_) {
            kde_id_ = id;
            if (!blur_) {
                changed_(owner_);
            }
        }
    }
}

/**
 * @brief Record compositor support for optional surface effects.
 * @param data Data supplied by the caller.
 * @param manager Manager.
 * @param flags Options combined as a bit mask.
 */
void WaylandBackgroundEffects::OnCapabilities(void* data, wl_proxy* manager, std::uint32_t flags) {
    auto&      effects = *static_cast<WaylandBackgroundEffects*>(data);
    const bool blur    = (flags & 1u) != 0;
    if (manager == effects.ext_ && std::exchange(effects.blur_, blur) != blur) {
        effects.changed_(effects.owner_);
    }
}

/**
 * @brief Release the manager when its registry global disappears.
 * @param id Stable identifier for the target.
 */
void WaylandBackgroundEffects::Remove(std::uint32_t id) {
    const auto previous = Provider();
    if (ext_ && id == ext_id_) {
        blur_ = false;
        Destroy(std::exchange(ext_, nullptr));
    } else if (kde_ && id == kde_id_) {
        wl_proxy_destroy(std::exchange(kde_, nullptr));
    } else {
        return;
    }
    if (Provider() != previous) {
        changed_(owner_);
    }
}

/**
 * @brief Release all compositor objects retained by the effect manager.
 */
void WaylandBackgroundEffects::Close() noexcept {
    blur_ = false;
    Destroy(std::exchange(ext_, nullptr));
    if (kde_) {
        wl_proxy_destroy(std::exchange(kde_, nullptr));
    }
}

/**
 * @brief Identify the active compositor effect implementation.
 * @return Backdrop mechanism supplied by the compositor.
 */
WindowBackdropProvider WaylandBackgroundEffects::Provider() const noexcept {
    if (ext_ && blur_) {
        return WindowBackdropProvider::WAYLAND_EXT;
    }
    if (kde_) {
        return WindowBackdropProvider::WAYLAND_KDE;
    }
    return WindowBackdropProvider::NONE;
}

/**
 * @brief Create a surface effect using the advertised compositor capabilities.
 * @param compositor Compositor.
 * @param surface Native or rendering surface.
 * @return Effect object, or null if the compositor cannot create one.
 */
wl_proxy* WaylandBackgroundEffects::Create(wl_compositor* compositor, wl_surface* surface) const {
    const auto provider = Provider();
    if (!compositor || !surface || provider == WindowBackdropProvider::NONE) {
        return nullptr;
    }
    auto* region = wl_compositor_create_region(compositor);
    if (!region) {
        return nullptr;
    }

    /*
     * A single surface-local region covers every allowed logical size. It is clipped on commit.
     */
    wl_region_add(region, 0, 0, 65536, 65536);
    const bool ext    = provider == WindowBackdropProvider::WAYLAND_EXT;
    auto*      effect = ext ? wl_proxy_marshal_flags(ext_, 1, &kEffect, 1, 0, nullptr, surface)
                            : wl_proxy_marshal_flags(kde_, 0, &kBlur, 1, 0, nullptr, surface);
    if (effect) {
        wl_proxy_marshal_flags(effect, 1, nullptr, 1, 0, region);
        if (!ext) {
            wl_proxy_marshal_flags(effect, 0, nullptr, 1, 0);
        }
    }
    wl_region_destroy(region);
    return effect;
}

/**
 * @brief Release a reference and retire the object when its last owner leaves.
 * @param surface Native or rendering surface.
 * @param effect Native effect selected for the operation.
 * @param provider Provider.
 */
void WaylandBackgroundEffects::Release(
    wl_surface*            surface,
    wl_proxy*              effect,
    WindowBackdropProvider provider) const noexcept {
    if (!effect) {
        return;
    }
    if (provider == WindowBackdropProvider::WAYLAND_KDE) {
        if (kde_) {
            wl_proxy_marshal_flags(kde_, 1, nullptr, 1, 0, surface);
        }
        Destroy(effect, 2);
    } else {
        Destroy(effect);
    }
}

}
