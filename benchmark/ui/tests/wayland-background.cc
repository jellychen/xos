/** Headless Wayland wire fixture. Link with background-effect.cc, without a compositor. */
#include "backend/platform/linux/wayland/background-effect.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace XOS::UI;
using namespace XOS::UI::Detail;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL %d %s\n", __LINE__, #expr); \
    std::abort(); } } while (false)

struct wl_proxy {
    const wl_interface* type = nullptr;
    bool alive = false;
};

namespace {
wl_proxy registry, compositor, surface, region, ext, kde, effect;
using Capabilities = void (*)(void*, wl_proxy*, std::uint32_t);
Capabilities capabilities{};
void* listenerData{};
bool failRegion = false, covered = false, committed = false;
unsigned binds = 0, unset = 0;
}

extern "C" {
const wl_interface wl_region_interface{"wl_region", 1, 0, nullptr, 0, nullptr};
const wl_interface wl_surface_interface{"wl_surface", 1, 0, nullptr, 0, nullptr};

uint32_t wl_proxy_get_version(wl_proxy*) { return 1; }
void wl_proxy_destroy(wl_proxy* proxy) {
    CHECK(proxy == &kde && kde.alive);
    kde.alive = false;
}
int wl_proxy_add_listener(wl_proxy* proxy, void (**listener)(void), void* data) {
    CHECK(proxy == &ext && std::string_view(ext.type->events[0].name) == "capabilities");
    capabilities = reinterpret_cast<Capabilities>(listener[0]);
    listenerData = data;
    return 0;
}

wl_proxy* wl_proxy_marshal_flags(wl_proxy* proxy, uint32_t opcode, const wl_interface* type,
                                 uint32_t version, uint32_t flags, ...) {
    CHECK(version == 1);
    if (proxy == &registry) {
        CHECK(opcode == WL_REGISTRY_BIND && type && !flags);
        ++binds;
        const auto name = std::string_view(type->name);
        CHECK(name == "ext_background_effect_manager_v1" || name == "org_kde_kwin_blur_manager");
        auto& bound = name == "org_kde_kwin_blur_manager" ? kde : ext;
        CHECK(!bound.alive);
        bound = {type, true};
        return &bound;
    }
    if (proxy == &compositor) {
        CHECK(opcode == WL_COMPOSITOR_CREATE_REGION && type == &wl_region_interface && !region.alive);
        if (failRegion) return nullptr;
        region = {type, true};
        covered = committed = false;
        return &region;
    }
    CHECK(proxy->alive);
    if (flags & WL_MARSHAL_FLAG_DESTROY) {
        if (proxy == &region) CHECK(opcode == WL_REGION_DESTROY);
        else if (proxy == &effect && std::string_view(proxy->type->name) == "org_kde_kwin_blur") {
            CHECK(opcode == 2);
        } else CHECK(opcode == 0);
        proxy->alive = false;
        return nullptr;
    }
    if (proxy == &region) {
        CHECK(opcode == WL_REGION_ADD);
        va_list args;
        va_start(args, flags);
        CHECK(va_arg(args, int) == 0 && va_arg(args, int) == 0);
        CHECK(va_arg(args, int) >= 16384 && va_arg(args, int) >= 16384);
        va_end(args);
        covered = true;
    } else if (proxy == &kde && opcode == 1) {
        ++unset;
    } else if (proxy == &ext || proxy == &kde) {
        CHECK(covered && !effect.alive && type && opcode == (proxy == &ext ? 1u : 0u));
        CHECK(std::string_view(type->name) == (proxy == &ext ? "ext_background_effect_surface_v1"
                                                              : "org_kde_kwin_blur"));
        CHECK(std::string_view(proxy->type->methods[opcode].signature) == "no");
        effect = {type, true};
        return &effect;
    } else {
        CHECK(proxy == &effect && region.alive && covered);
        if (opcode == 1) {
            va_list args;
            va_start(args, flags);
            CHECK(va_arg(args, wl_region*) == reinterpret_cast<wl_region*>(&region));
            va_end(args);
        } else {
            CHECK(opcode == 0 && std::string_view(proxy->type->name) == "org_kde_kwin_blur");
            committed = true;
        }
    }
    return nullptr;
}
}

int main() {
    using Provider = WindowBackdropProvider;
    unsigned notifications = 0;
    WaylandBackgroundEffects effects(&notifications, [](void* owner) {
        ++*static_cast<unsigned*>(owner);
    });
    auto* globals = reinterpret_cast<wl_registry*>(&registry);
    auto* desktop = reinterpret_cast<wl_compositor*>(&compositor);
    auto* client = reinterpret_cast<wl_surface*>(&surface);
    const auto check = [&](Provider provider) {
        CHECK(effects.Provider() == provider);
        auto* active = effects.Create(desktop, client);
        CHECK(!region.alive && active == &effect && effect.alive && covered);
        CHECK(committed == (provider == Provider::WAYLAND_KDE));
        effects.Release(client, active, provider);
        CHECK(!effect.alive);
    };
    effects.Bind(globals, 1, "ext_background_effect_manager_v1");
    CHECK(capabilities && !effects.Create(desktop, client));
    capabilities(listenerData, &ext, 2);
    CHECK(!notifications && effects.Provider() == Provider::NONE);
    effects.Bind(globals, 2, "org_kde_kwin_blur_manager");
    effects.Bind(globals, 3, "org_kde_kwin_blur_manager");
    CHECK(notifications == 1 && binds == 2);
    check(Provider::WAYLAND_KDE);
    capabilities(listenerData, &ext, 1);
    capabilities(listenerData, &ext, 1);
    CHECK(notifications == 2);
    check(Provider::WAYLAND_EXT);
    failRegion = true;
    CHECK(!effects.Create(desktop, client) && !effect.alive);
    failRegion = false;
    capabilities(listenerData, &ext, 0);
    check(Provider::WAYLAND_KDE);
    CHECK(notifications == 3 && unset == 2);
    effects.Remove(2);
    CHECK(!kde.alive && effects.Provider() == Provider::NONE && notifications == 4);
    capabilities(listenerData, &ext, 1);
    check(Provider::WAYLAND_EXT);
    effects.Remove(1);
    CHECK(!ext.alive && effects.Provider() == Provider::NONE && notifications == 6);
    effects.Close();
    std::puts("PASS Wayland blur selection, region, reconfiguration, fallback and teardown");
}
