/**
 * @file layer-shell.cc
 * @brief Negotiates layer-shell v2 to v4 and optional on-demand keyboard focus.
 */

#include "layer-shell.h"

namespace XOS::UI::Detail::LayerShell {
namespace {
/**
 * @brief Version 1 configure and close events.
 */
constexpr wl_message events[]{
    {"configure", "uuu", nullptr},
    {   "closed",    "", nullptr}
};

/**
 * @brief Requests are indexed by their wire opcode, including the v2 stacking request.
 */
constexpr wl_message requests[]{
    {                  "set_size",   "uu", nullptr},
    {                "set_anchor",    "u", nullptr},
    {        "set_exclusive_zone",    "i", nullptr},
    {                "set_margin", "iiii", nullptr},
    {"set_keyboard_interactivity",    "u", nullptr},
    {                 "get_popup",    "o", nullptr},
    {             "ack_configure",    "u", nullptr},
    {                   "destroy",     "", nullptr},
    {                 "set_layer",   "2u", nullptr}
};

/**
 * @brief Role constructed by get_layer_surface.
 */
const wl_interface  roleType{"zwlr_layer_surface_v1", 4, 9, requests, 2, events};
const wl_interface* types[]{
    &roleType,
    &wl_surface_interface,
    &wl_output_interface,
    nullptr,
    nullptr};
const wl_message create[]{
    {"get_layer_surface", "no?ous",   types},
    {          "destroy",      "3", nullptr}
};
}

/**
 * @brief Registry metadata used when binding the compositor's layer-shell global.
 */
const wl_interface kManager{"zwlr_layer_shell_v1", 4, 2, create, 0, nullptr};

/**
 * @brief Assign a layer role on the compositor-selected output.
 * @param manager Registry proxy supporting the version 2 stacking request.
 * @param surface Native surface without an existing role.
 * @param above Whether to request the overlay layer.
 * @return Newly owned role proxy, or null on failure.
 */
wl_proxy* Create(wl_proxy* manager, wl_surface* surface, bool above) {
    auto* role = wl_proxy_marshal_flags(
        manager,
        0,
        &roleType,
        wl_proxy_get_version(manager),
        0,
        nullptr,
        surface,
        nullptr,
        above ? 3u : 1u,
        "nerion");
    if (role) {
        /*
         * Position against the complete output and let input focus remain with normal applications.
         */
        wl_proxy_marshal_flags(role, 1, nullptr, 2, 0, 5u);
        wl_proxy_marshal_flags(role, 2, nullptr, 2, 0, -1);
    }
    return role;
}

/**
 * @brief Set the size and margins to apply with the next surface commit.
 * @param role Owned layer surface.
 * @param width Logical width in surface coordinates.
 * @param height Logical height in surface coordinates.
 * @param left Left margin relative to the assigned output.
 * @param top Top margin relative to the assigned output.
 */
void EnableOnDemandFocus(wl_proxy* role) {
    if (wl_proxy_get_version(role) >= 4) {
        wl_proxy_marshal_flags(role, 4, nullptr, 4, 0, 2u);
    }
}

/**
 * @brief Convert the requested placement to layer-shell anchor flags.
 * @param role Semantic role exposed to the platform.
 * @param index Zero-based position in the collection.
 */
void Anchor(wl_proxy* role, unsigned index) {
    if (index >= 9) {
        return;
    }

    /*
     * The compositor assigns the output. Unanchored axes are centered.
     */
    const unsigned horizontal[] = {4u, 0u, 8u};
    const unsigned vertical[]   = {1u, 0u, 2u};
    wl_proxy_marshal_flags(role, 1, nullptr, 2, 0, horizontal[index % 3] | vertical[index / 3]);
    wl_proxy_marshal_flags(role, 2, nullptr, 2, 0, 0);  // respect exclusive panels
    wl_proxy_marshal_flags(role, 3, nullptr, 2, 0, 0, 0, 0, 0);
}

/**
 * @brief Set the size and margins to apply with the next surface commit.
 * @param role Owned layer surface.
 * @param width Logical width in surface coordinates.
 * @param height Logical height in surface coordinates.
 * @param left Left margin relative to the assigned output.
 * @param top Top margin relative to the assigned output.
 */
void Place(wl_proxy* role, int width, int height, int left, int top) {
    wl_proxy_marshal_flags(role, 0, nullptr, 2, 0, unsigned(width), unsigned(height));
    wl_proxy_marshal_flags(role, 3, nullptr, 2, 0, top, 0, 0, left);
}

/**
 * @brief Update stacking with the next surface commit.
 * @param role Live layer surface.
 * @param above Whether this surface belongs in the overlay layer.
 */
void SetAbove(wl_proxy* role, bool above) {
    wl_proxy_marshal_flags(role, 8, nullptr, 2, 0, above ? 3u : 1u);
}

/**
 * @brief Accept a compositor configure before submitting the corresponding buffer.
 * @param role Layer surface that delivered the configure.
 * @param serial Serial supplied by the configure event.
 */
void Acknowledge(wl_proxy* role, std::uint32_t serial) {
    wl_proxy_marshal_flags(role, 6, nullptr, 2, 0, serial);
}

/**
 * @brief Retire the layer role before its underlying surface.
 * @param role Owned layer proxy, or null when construction stopped early.
 */
void Destroy(wl_proxy* role) {
    if (role) {
        wl_proxy_marshal_flags(role, 7, nullptr, 2, WL_MARSHAL_FLAG_DESTROY);
    }
}
}
