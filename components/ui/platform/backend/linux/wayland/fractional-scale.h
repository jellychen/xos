/**
 * @file fractional-scale.h
 * @brief Binds Wayland fractional-scale and viewporter objects.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_FRACTIONAL_SCALE_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_FRACTIONAL_SCALE_H

#include <wayland-client.h>

#include <cstdint>

namespace XOS::UI::Detail::WaylandScaling {

/**
 * @brief Protocol denominator for preferred surface scales.
 */
inline constexpr std::uint32_t kScaleUnit = 120;

/**
 * @brief Version-one fractional scale manager interface.
 */
extern const wl_interface kScaleManager;

/**
 * @brief Version-one viewporter global interface.
 */
extern const wl_interface kViewporter;

/**
 * @brief Subscribe to the compositor's preferred scale for a surface.
 * @param manager Borrowed fractional scale manager.
 * @param surface Borrowed surface which outlives the subscription.
 * @param listener Stable protocol listener for the preferred scale event.
 * @param data Borrowed listener state.
 * @return Owned scale proxy or null if the request could not be installed.
 */
[[nodiscard]] wl_proxy* ObserveScale(
    wl_proxy* manager, wl_surface* surface, void (**listener)(void), void* data);

/**
 * @brief Extend a surface with a viewport for fractionally scaled buffers.
 * @param viewporter Borrowed viewporter global.
 * @param surface Borrowed surface which outlives the viewport.
 * @return Owned viewport proxy or null on allocation failure.
 */
[[nodiscard]] wl_proxy* CreateViewport(wl_proxy* viewporter, wl_surface* surface);

/**
 * @brief Set the logical destination to apply with the next buffer commit.
 * @param viewport Borrowed viewport.
 * @param width Positive logical width.
 * @param height Positive logical height.
 */
void SetDestination(wl_proxy* viewport, int width, int height);

/**
 * @brief Retire a fractional-scale or viewporter proxy.
 * @param proxy Owned protocol object, or null.
 */
void Destroy(wl_proxy* proxy) noexcept;

}

#endif
