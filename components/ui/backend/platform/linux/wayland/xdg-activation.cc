/**
 * @file xdg-activation.cc
 * @brief Implements the native Wayland activation token exchange.
 */

#include "xdg-activation.h"

namespace XOS::UI::Detail::XdgActivation {
namespace {

/**
 * @brief Token wire signatures in xdg_activation_token_v1 opcode order.
 */
const wl_interface* kSerialArgs[]{nullptr, &wl_seat_interface};
const wl_interface* kSourceArgs[]{&wl_surface_interface};
const wl_message    kTokenRequests[]{
    { "set_serial", "uo", kSerialArgs},
    { "set_app_id",  "s",     nullptr},
    {"set_surface",  "o", kSourceArgs},
    {     "commit",   "",     nullptr},
    {    "destroy",   "",     nullptr},
};
const wl_message kTokenEvents[]{
    {"done", "s", nullptr},
};
const wl_interface
    kTokenInterface{"xdg_activation_token_v1", 1, 5, kTokenRequests, 1, kTokenEvents};

/**
 * @brief Manager wire signatures in xdg_activation_v1 opcode order.
 */
const wl_interface* kTokenArgs[]{&kTokenInterface};
const wl_interface* kActivateArgs[]{nullptr, &wl_surface_interface};
const wl_message    kRequests[]{
    {             "destroy",   "",       nullptr},
    {"get_activation_token",  "n",    kTokenArgs},
    {            "activate", "so", kActivateArgs},
};

}

const wl_interface kInterface{"xdg_activation_v1", 1, 3, kRequests, 0, nullptr};

/**
 * @brief Associate the token with recent input and submit its request.
 * @param manager Borrowed activation manager.
 * @param source Surface where the last input occurred, or null.
 * @param seat Input seat, if available.
 * @param serial Last input serial from the seat, or zero.
 * @param listener Stable token listener.
 * @param data Listener context valid until token destruction.
 * @return Owned token proxy or null when no request was queued.
 */
wl_proxy* RequestToken(
    wl_proxy*     manager,
    wl_surface*   source,
    wl_seat*      seat,
    std::uint32_t serial,
    void (**listener)(void),
    void* data) {
    auto* token = wl_proxy_marshal_flags(manager, 1, &kTokenInterface, 1, 0, nullptr);
    if (!token) {
        return nullptr;
    }
    if (wl_proxy_add_listener(token, listener, data) < 0) {
        DestroyToken(token);
        return nullptr;
    }
    if (source) {
        wl_proxy_marshal_flags(token, 2, nullptr, 1, 0, source);
    }
    if (serial && seat) {
        wl_proxy_marshal_flags(token, 0, nullptr, 1, 0, serial, seat);
    }
    wl_proxy_marshal_flags(token, 3, nullptr, 1, 0);
    return token;
}

/**
 * @brief Pass an issued token to the compositor's activation policy.
 * @param manager Borrowed activation manager.
 * @param surface Target surface.
 * @param token Opaque compositor token.
 */
void Activate(wl_proxy* manager, wl_surface* surface, const char* token) {
    wl_proxy_marshal_flags(manager, 2, nullptr, 1, 0, token, surface);
}

/**
 * @brief Destroy the client's token proxy without invalidating an issued token.
 * @param token Owned token proxy, or null.
 */
void DestroyToken(wl_proxy* token) {
    if (token) {
        wl_proxy_marshal_flags(token, 4, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
}

}
