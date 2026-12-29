/**
 * @file fractional-scale.cc
 * @brief Marshals the compositor scale subscription and logical viewport.
 */

#include "fractional-scale.h"

namespace XOS::UI::Detail::WaylandScaling {
namespace {

/**
 * @brief Protocol destruction request shared by both extension families.
 */
constexpr wl_message kDestroy{"destroy", "", nullptr};

/**
 * @brief Fractional-scale events in native opcode order.
 */
constexpr wl_message kScaleEvents[]{
    {"preferred_scale", "u", nullptr}
};

/**
 * @brief Per-surface object used to receive the compositor scale.
 */
const wl_interface kSurfaceScale{"wp_fractional_scale_v1", 1, 1, &kDestroy, 1, kScaleEvents};

/**
 * @brief Fractional scale manager requests and their object arguments.
 */
const wl_interface* kSurfaceScaleArgs[]{&kSurfaceScale, &wl_surface_interface};
const wl_message    kScaleRequests[]{
    kDestroy,
    {"get_fractional_scale", "no", kSurfaceScaleArgs},
};

/**
 * @brief Viewport requests in native opcode order.
 */
constexpr wl_message kViewportRequests[]{
    kDestroy,
    {     "set_source", "ffff", nullptr},
    {"set_destination",   "ii", nullptr},
};

/**
 * @brief Per-surface object used to keep the surface layout size independent of the buffer.
 */
const wl_interface kViewport{"wp_viewport", 1, 3, kViewportRequests, 0, nullptr};

/**
 * @brief Viewporter requests and their object arguments.
 */
const wl_interface* kViewportArgs[]{&kViewport, &wl_surface_interface};
const wl_message    kViewporterRequests[]{
    kDestroy,
    {"get_viewport", "no", kViewportArgs},
};

}

const wl_interface
    kScaleManager{"wp_fractional_scale_manager_v1", 1, 2, kScaleRequests, 0, nullptr};
const wl_interface kViewporter{"wp_viewporter", 1, 2, kViewporterRequests, 0, nullptr};

/**
 * @brief Create the compositor scale endpoint and install its event listener.
 * @param manager Borrowed fractional scale manager.
 * @param surface Borrowed surface receiving the scale.
 * @param listener Stable handler for preferred_scale.
 * @param data Borrowed listener state.
 * @return Owned scale proxy, or null when setup fails.
 */
wl_proxy*
ObserveScale(wl_proxy* manager, wl_surface* surface, void (**listener)(void), void* data) {
    auto* scale = wl_proxy_marshal_flags(manager, 1, &kSurfaceScale, 1, 0, nullptr, surface);
    if (scale && wl_proxy_add_listener(scale, listener, data) < 0) {
        Destroy(scale);
        return nullptr;
    }
    return scale;
}

/**
 * @brief Create the viewport associated with the surface's pending buffer state.
 * @param viewporter Borrowed viewporter global.
 * @param surface Borrowed surface receiving the viewport.
 * @return Owned viewport or null.
 */
wl_proxy* CreateViewport(wl_proxy* viewporter, wl_surface* surface) {
    return wl_proxy_marshal_flags(viewporter, 1, &kViewport, 1, 0, nullptr, surface);
}

/**
 * @brief Queue logical dimensions for the next buffer commit.
 * @param viewport Borrowed viewport.
 * @param width Positive logical destination width.
 * @param height Positive logical destination height.
 */
void SetDestination(wl_proxy* viewport, int width, int height) {
    wl_proxy_marshal_flags(viewport, 2, nullptr, 1, 0, width, height);
}

/**
 * @brief Remove the native object and invalidate its local proxy.
 * @param proxy Owned scale or viewport protocol object, or null.
 */
void Destroy(wl_proxy* proxy) noexcept {
    if (proxy) {
        wl_proxy_marshal_flags(proxy, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
}

}
