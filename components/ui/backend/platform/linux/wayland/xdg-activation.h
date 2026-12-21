/**
 * @file xdg-activation.h
 * @brief Declares the xdg-activation v1 requests used by desktop windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WAYLAND_XDG_ACTIVATION_H
#define NXR_UI_BACKEND_PLATFORM_WAYLAND_XDG_ACTIVATION_H

#include <wayland-client.h>

#include <cstdint>

namespace XOS::UI::Detail::XdgActivation {

/**
 * @brief Registry interface for the compositor's optional activation manager.
 */
extern const wl_interface kInterface;

/**
 * @brief Request a compositor token for an application window activation.
 * @param manager Borrowed xdg_activation_v1 proxy.
 * @param source Surface that received the triggering input, if available.
 * @param seat Seat associated with the triggering event, if available.
 * @param serial Serial of the triggering event, or zero when unavailable.
 * @param listener Stable listener table for the token's done event.
 * @param data Receiver context held until the token is destroyed.
 * @return Owned token proxy, or null when the request cannot be created.
 */
[[nodiscard]] wl_proxy* RequestToken(
    wl_proxy*     manager,
    wl_surface*   source,
    wl_seat*      seat,
    std::uint32_t serial,
    void (**listener)(void),
    void*         data);

/**
 * @brief Ask the compositor to activate a surface with its issued token.
 * @param manager Borrowed xdg_activation_v1 proxy.
 * @param surface Target Wayland surface.
 * @param token Opaque compositor token, borrowed for the call.
 */
void Activate(wl_proxy* manager, wl_surface* surface, const char* token);

/**
 * @brief Release a token proxy when done or when its receiver closes.
 * @param token Owned token proxy, or null.
 */
void DestroyToken(wl_proxy* token);

}

#endif
