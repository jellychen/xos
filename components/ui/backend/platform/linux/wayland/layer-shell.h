/**
 * @file layer-shell.h
 * @brief Native placement of renderer-owned desktop overlays on Wayland compositors.
 */

#ifndef XOS_UI_WAYLAND_LAYER_SHELL_H
#define XOS_UI_WAYLAND_LAYER_SHELL_H
#include <wayland-client.h>
#include <cstdint>

namespace XOS::UI::Detail::LayerShell {
/**
 * @brief Protocol metadata for dynamic placement and optional v4 keyboard focus.
 */
extern const wl_interface kManager;

/**
 * @brief Assign a layer role on the compositor-selected output.
 * @param manager Registry proxy supporting the version 2 stacking request.
 * @param surface Native surface without an existing role.
 * @param above Whether to request the overlay layer.
 * @return Newly owned role proxy, or null on failure.
 */
wl_proxy* Create(wl_proxy* manager, wl_surface* surface, bool above);

/**
 * @brief Set the size and margins to apply with the next surface commit.
 * @param role Owned layer surface.
 * @param width Logical width in surface coordinates.
 * @param height Logical height in surface coordinates.
 * @param left Left margin relative to the assigned output.
 * @param top Top margin relative to the assigned output.
 */
void Place(wl_proxy* role, int width, int height, int left, int top);

/**
 * @brief Convert the requested placement to layer-shell anchor flags.
 * @param role Semantic role exposed to the platform.
 * @param index Zero-based position in the collection.
 */
void Anchor(wl_proxy* role, unsigned index);

/**
 * @brief Allow the compositor to focus the layer in response to user input.
 * @param role Semantic role exposed to the platform.
 */
void EnableOnDemandFocus(wl_proxy* role);

/**
 * @brief Update stacking with the next surface commit.
 * @param role Live layer surface.
 * @param above Whether this surface belongs in the overlay layer.
 */
void SetAbove(wl_proxy* role, bool above);

/**
 * @brief Accept a compositor configure before submitting the corresponding buffer.
 * @param role Layer surface that delivered the configure.
 * @param serial Serial supplied by the configure event.
 */
void Acknowledge(wl_proxy* role, std::uint32_t serial);

/**
 * @brief Retire the layer role before its underlying surface.
 * @param role Owned layer proxy, or null when construction stopped early.
 */
void Destroy(wl_proxy* role);
}

#endif
