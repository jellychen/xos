/**
 * @file status-notifier-menu.cc
 * @brief Marshals static menu actions for StatusNotifierItem hosts.
 */

#include "status-notifier-menu.h"

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include <memory>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns a reference obtained from a D-Bus input tuple.
 */
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

/**
 * @brief Menu revision for the fixed layout supplied at registration.
 */
constexpr guint32 kMenuRevision = 1;

/**
 * @brief Looks up a positive D-Bus menu ID in display order.
 * @param items Menu items backing the exported layout.
 * @param id D-Bus ID, separate from the application's own action ID.
 * @return The borrowed item or null for the root or an unknown ID.
 */
const TrayMenuItem* MenuItem(std::span<const TrayMenuItem> items, gint32 id) {
    return id > 0 && static_cast<std::size_t>(id) <= items.size() ? &items[id - 1] : nullptr;
}

/**
 * @brief Checks the property filter sent by a desktop host.
 * @param requested Array of requested property names, empty for all properties.
 * @param property Property name to compare.
 * @return True when the property belongs in the reply.
 */
bool IncludesProperty(GVariant* requested, std::string_view property) {
    if (!g_variant_n_children(requested)) {
        return true;
    }
    GVariantIter names;
    g_variant_iter_init(&names, requested);
    const gchar* name = nullptr;
    while (g_variant_iter_next(&names, "&s", &name)) {
        if (property == name) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Builds the property set for the root or a single action.
 * @param item Borrowed action, or null for the root.
 * @param names Optional property-name filter from the client.
 * @return Floating dictionary ready for inclusion in a D-Bus reply.
 */
GVariant* MenuProperties(const TrayMenuItem* item, GVariant* names) {
    GVariantBuilder properties;
    g_variant_builder_init(&properties, G_VARIANT_TYPE_VARDICT);
    if (!item) {
        if (IncludesProperty(names, "children-display")) {
            g_variant_builder_add(
                &properties, "{sv}", "children-display", g_variant_new_string("submenu"));
        }
    } else {
        if (IncludesProperty(names, "label")) {
            g_variant_builder_add(
                &properties, "{sv}", "label", g_variant_new_string(item->label_.c_str()));
        }
        if (IncludesProperty(names, "enabled")) {
            g_variant_builder_add(
                &properties, "{sv}", "enabled", g_variant_new_boolean(item->enabled_));
        }
        if (IncludesProperty(names, "visible")) {
            g_variant_builder_add(&properties, "{sv}", "visible", g_variant_new_boolean(true));
        }
    }
    return g_variant_builder_end(&properties);
}

/**
 * @brief Builds the requested flat menu layout.
 * @param items Menu items in display order.
 * @param id Root ID or an action ID known to the caller.
 * @param depth Maximum recursion depth, with -1 meaning unlimited.
 * @param names Requested child and root properties.
 * @return Floating D-Bus layout tuple.
 */
GVariant*
MenuLayout(std::span<const TrayMenuItem> items, gint32 id, gint32 depth, GVariant* names) {
    GVariantBuilder children;
    g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
    if (id == 0 && depth != 0) {
        for (std::size_t index = 0; index < items.size(); ++index) {
            g_variant_builder_add(
                &children, "v", MenuLayout(items, static_cast<gint32>(index + 1), 0, names));
        }
    }
    return g_variant_new(
        "(i@a{sv}@av)",
        id,
        MenuProperties(MenuItem(items, id), names),
        g_variant_builder_end(&children));
}

/**
 * @brief Builds property entries for each known ID that the host requested.
 * @param items Menu whose properties were requested.
 * @param ids D-Bus array of root or action identifiers.
 * @param names Property-name filter from the desktop host.
 * @return Floating array of ID and property-dictionary pairs.
 */
GVariant* MenuGroup(std::span<const TrayMenuItem> items, GVariant* ids, GVariant* names) {
    GVariantBuilder group;
    g_variant_builder_init(&group, G_VARIANT_TYPE("a(ia{sv})"));
    if (!g_variant_n_children(ids)) {
        // An empty ID list requests the complete menu, including its root.
        g_variant_builder_add(&group, "(i@a{sv})", 0, MenuProperties(nullptr, names));
        for (std::size_t index = 0; index < items.size(); ++index) {
            g_variant_builder_add(
                &group,
                "(i@a{sv})",
                static_cast<gint32>(index + 1),
                MenuProperties(&items[index], names));
        }
        return g_variant_builder_end(&group);
    }
    GVariantIter entries;
    g_variant_iter_init(&entries, ids);
    gint32 id = 0;
    while (g_variant_iter_next(&entries, "i", &id)) {
        const auto* item = MenuItem(items, id);
        if (id == 0 || item) {
            g_variant_builder_add(&group, "(i@a{sv})", id, MenuProperties(item, names));
        }
    }
    return g_variant_builder_end(&group);
}

/**
 * @brief Forwards one enabled menu selection while accepting informational menu events.
 * @param items Menu items backing the action IDs.
 * @param parameters Event tuple containing the desktop action identifier.
 * @param signal Backend callback for selected actions.
 * @return The rejected ID when it does not identify a valid menu item.
 */
std::optional<gint32> DispatchMenuEvent(
    std::span<const TrayMenuItem> items,
    GVariant*                     parameters,
    const TrayCallback&           signal) {
    gint32       id   = 0;
    const gchar* type = nullptr;
    g_variant_get_child(parameters, 0, "i", &id);
    g_variant_get_child(parameters, 1, "&s", &type);
    const auto* item = MenuItem(items, id);
    if (id != 0 && !item) {
        return id;
    }
    if (item && item->enabled_ && std::string_view(type) == "clicked") {
        signal({TrayEventKind::MENU_ACTION, item->id_});
    }
    return std::nullopt;
}

/**
 * @brief Rejects a menu request that cannot be resolved against the exported layout.
 * @param invocation Current D-Bus call receiving the error.
 */
void InvalidMenuRequest(GDBusMethodInvocation* invocation) {
    g_dbus_method_invocation_return_error(
        invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "Unknown tray menu item or property");
}

}  // namespace

/**
 * @brief Returns the current menu revision and corresponding tree for a valid request.
 * @param items Menu items in display order.
 * @param id Requested root or action ID.
 * @param depth Maximum recursion depth, or -1 for the entire layout.
 * @param names Requested properties, or an empty array for all properties.
 * @return Floating layout reply or null for an invalid ID or depth.
 */
GVariant* BuildStatusNotifierMenuLayout(
    std::span<const TrayMenuItem> items,
    gint32                        id,
    gint32                        depth,
    GVariant*                     names) {
    if (depth < -1 || (id != 0 && !MenuItem(items, id))) {
        return nullptr;
    }
    return g_variant_new("(u@(ia{sv}av))", kMenuRevision, MenuLayout(items, id, depth, names));
}

/**
 * @brief Serves menu metadata and maps a desktop selection to the application action.
 * @param method D-Bus menu method name.
 * @param parameters Borrowed D-Bus input tuple.
 * @param invocation Native call receiving the result.
 * @param items Immutable actions for the tray item.
 * @param signal Worker callback for enabled actions.
 */
void HandleStatusNotifierMenuMethod(
    std::string_view              method,
    GVariant*                     parameters,
    GDBusMethodInvocation*        invocation,
    std::span<const TrayMenuItem> items,
    const TrayCallback&           signal) {
    if (method == "GetLayout") {
        gint32    id       = 0;
        gint32    depth    = 0;
        GVariant* rawNames = nullptr;
        g_variant_get(parameters, "(ii@as)", &id, &depth, &rawNames);
        const Variant names(rawNames, g_variant_unref);
        auto*         reply = BuildStatusNotifierMenuLayout(items, id, depth, names.get());
        if (!reply) {
            InvalidMenuRequest(invocation);
            return;
        }
        g_dbus_method_invocation_return_value(invocation, reply);
    } else if (method == "GetGroupProperties") {
        const Variant ids(g_variant_get_child_value(parameters, 0), g_variant_unref);
        const Variant names(g_variant_get_child_value(parameters, 1), g_variant_unref);
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(@a(ia{sv}))", MenuGroup(items, ids.get(), names.get())));
    } else if (method == "GetProperty") {
        gint32       id   = 0;
        const gchar* name = nullptr;
        g_variant_get(parameters, "(i&s)", &id, &name);
        const auto* item = MenuItem(items, id);
        if (id != 0 && !item) {
            InvalidMenuRequest(invocation);
            return;
        }
        const Variant names(g_variant_ref_sink(g_variant_new_strv(&name, 1)), g_variant_unref);
        const Variant properties(
            g_variant_ref_sink(MenuProperties(item, names.get())), g_variant_unref);
        const Variant value(
            g_variant_lookup_value(properties.get(), name, nullptr), g_variant_unref);
        if (!value) {
            InvalidMenuRequest(invocation);
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", value.get()));
    } else if (method == "Event") {
        if (DispatchMenuEvent(items, parameters, signal)) {
            InvalidMenuRequest(invocation);
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
    } else if (method == "EventGroup") {
        GVariantBuilder rejected;
        g_variant_builder_init(&rejected, G_VARIANT_TYPE("ai"));
        const Variant events(g_variant_get_child_value(parameters, 0), g_variant_unref);
        for (gsize index = 0; index < g_variant_n_children(events.get()); ++index) {
            const Variant event(g_variant_get_child_value(events.get(), index), g_variant_unref);
            if (const auto id = DispatchMenuEvent(items, event.get(), signal)) {
                g_variant_builder_add(&rejected, "i", *id);
            }
        }
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(@ai)", g_variant_builder_end(&rejected)));
    } else if (method == "AboutToShow") {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", false));
    } else if (method == "AboutToShowGroup") {
        g_dbus_method_invocation_return_value(
            invocation,
            g_variant_new(
                "(@ai@ai)",
                g_variant_new_array(G_VARIANT_TYPE_INT32, nullptr, 0),
                g_variant_new_array(G_VARIANT_TYPE_INT32, nullptr, 0)));
    } else {
        g_dbus_method_invocation_return_error(
            invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD, "Unknown tray menu method");
    }
}

/**
 * @brief Reports metadata for a fixed-layout left-to-right D-Bus menu.
 * @param name Property name supplied by the desktop.
 * @return Floating property value or null for an unsupported property.
 */
GVariant* ReadStatusNotifierMenuProperty(std::string_view name) {
    if (name == "Version") {
        return g_variant_new_uint32(3);
    }
    if (name == "TextDirection") {
        return g_variant_new_string("ltr");
    }
    if (name == "Status") {
        return g_variant_new_string("normal");
    }
    return name == "IconThemePath" ? g_variant_new_strv(nullptr, 0) : nullptr;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
