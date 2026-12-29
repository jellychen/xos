/**
 * @file wayland-offer.h
 * @brief Track MIME types and negotiated actions for a Wayland data offer.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WAYLAND_OFFER_H
#define XOS_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WAYLAND_OFFER_H

#include <wayland-client.h>
#include <cstdint>

namespace XOS::UI::Detail {

/**
 * @brief Track MIME types and negotiated actions for a Wayland data offer.
 */
struct WaylandOffer {
    /**
     * @brief Preferred clipboard text MIME type, when available.
     */
    const char* text_ = nullptr;

    /**
     * @brief True when the source offers a file URI list.
     */
    bool files_ = false;

    /**
     * @brief Current action negotiated by data-device protocol v3.
     */
    std::uint32_t action_ = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WAYLAND_OFFER_H
