/**
 * @file bluez-events.cc
 * @brief Routes native BlueZ D-Bus signals to individual Bluetooth client sessions.
 */

#include "bluez-events.h"

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Owns a temporary GLib variant returned by an accessor.
 */
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

/**
 * @brief Registers a handler on the calling thread's default GLib context.
 * @param connection D-Bus connection receiving BlueZ events.
 * @param sender Trusted bus name.
 * @param interface Signal interface.
 * @param member Signal member name.
 * @param argument First argument filter, or null for all values.
 * @param callback Receiver called on the context.
 * @param owner Receiver context pointer.
 * @return Subscription identifier.
 */
guint Subscribe(
    GDBusConnection*    connection,
    const char*         sender,
    const char*         interface,
    const char*         member,
    const char*         argument,
    GDBusSignalCallback callback,
    BluezEvents*        owner) {
    return g_dbus_connection_signal_subscribe(
        connection,
        sender,
        interface,
        member,
        nullptr,
        argument,
        G_DBUS_SIGNAL_FLAGS_NONE,
        callback,
        owner,
        nullptr);
}

}  // namespace

/**
 * @brief Starts a private event loop for this client's BlueZ subscriptions.
 * @param connection Live bus connection with lifetime held by the backend.
 * @param notifications Queue receiving characteristic updates.
 */
BluezEvents::BluezEvents(
    GDBusConnection*                          connection,
    const std::shared_ptr<NotificationQueue>& notifications)
    : connection_(connection),
      context_(g_main_context_new()),
      loop_(g_main_loop_new(context_, FALSE)),
      notifications_(notifications) {
    g_main_context_push_thread_default(context_);
    changed_id_ = Subscribe(
        connection_,
        "org.bluez",
        "org.freedesktop.DBus.Properties",
        "PropertiesChanged",
        nullptr,
        Signal,
        this);
    added_id_ = Subscribe(
        connection_,
        "org.bluez",
        "org.freedesktop.DBus.ObjectManager",
        "InterfacesAdded",
        nullptr,
        Signal,
        this);
    removed_id_ = Subscribe(
        connection_,
        "org.bluez",
        "org.freedesktop.DBus.ObjectManager",
        "InterfacesRemoved",
        nullptr,
        Signal,
        this);
    owner_id_ = Subscribe(
        connection_,
        "org.freedesktop.DBus",
        "org.freedesktop.DBus",
        "NameOwnerChanged",
        "org.bluez",
        Signal,
        this);
    g_main_context_pop_thread_default(context_);
    try {
        worker_ = std::jthread([this] { g_main_loop_run(loop_); });
    } catch (...) {
        for (guint id : {changed_id_, added_id_, removed_id_, owner_id_}) {
            g_dbus_connection_signal_unsubscribe(connection_, id);
        }
        g_main_loop_unref(loop_);
        g_main_context_unref(context_);
        throw;
    }
}

/**
 * @brief Schedules loop shutdown and waits until its callbacks are no longer running.
 */
BluezEvents::~BluezEvents() {
    // Attach a source rather than calling quit directly, which could race the worker's first run.
    GSource* stop = g_idle_source_new();
    g_source_set_priority(stop, G_PRIORITY_HIGH);
    g_source_set_callback(
        stop,
        [](gpointer loop) -> gboolean {
            g_main_loop_quit(static_cast<GMainLoop*>(loop));
            return G_SOURCE_REMOVE;
        },
        loop_,
        nullptr);
    g_source_attach(stop, context_);
    g_source_unref(stop);
    worker_.join();
    for (guint id : {changed_id_, added_id_, removed_id_, owner_id_}) {
        g_dbus_connection_signal_unsubscribe(connection_, id);
    }
    // Release any cancelled deliveries while their context still exists.
    while (g_main_context_iteration(context_, FALSE)) {
    }
    g_main_loop_unref(loop_);
    g_main_context_unref(context_);
}

/**
 * @brief Opens an observation window for a single controller.
 * @param adapter BlueZ adapter object path.
 */
void BluezEvents::BeginScan(const std::string& adapter) {
    const std::lock_guard lock(mutex_);
    seen_.clear();
    scan_prefix_ = adapter + "/dev_";
}

/**
 * @brief Takes the result set and stops discovery event collection.
 * @return Observed device paths.
 */
std::set<std::string> BluezEvents::EndScan() {
    const std::lock_guard lock(mutex_);
    scan_prefix_.clear();
    return std::exchange(seen_, {});
}

/**
 * @brief Opens or closes the notification stream for a connection.
 * @param peer BlueZ peripheral path or an empty string to clear it.
 */
void BluezEvents::SetPeer(const std::string& peer) {
    const std::lock_guard lock(mutex_);
    ClearPeer();
    peer_ = peer;
    if (!peer_.empty()) {
        notifications_->Begin();
    }
}

/**
 * @brief Checks whether the event receiver still tracks a connection.
 * @return Whether an active peer is registered.
 */
bool BluezEvents::HasPeer() const {
    const std::lock_guard lock(mutex_);
    return !peer_.empty();
}

/**
 * @brief Adds a path-to-UUID mapping for received characteristic values.
 * @param path BlueZ characteristic object path.
 * @param service Canonical UUID of the service.
 * @param characteristic Canonical UUID of the characteristic.
 */
void BluezEvents::AddSubscription(
    const std::string& path,
    std::string_view   service,
    std::string_view   characteristic) {
    const std::lock_guard lock(mutex_);
    if (!peer_.empty()) {
        subscriptions_.try_emplace(path, service, characteristic);
    }
}

/**
 * @brief Stops receiving value updates for this path.
 * @param path Characteristic object path.
 */
void BluezEvents::RemoveSubscription(const std::string& path) {
    const std::lock_guard lock(mutex_);
    subscriptions_.erase(path);
}

/**
 * @brief Looks up a subscription owned by this client.
 * @param path Characteristic object path.
 * @return Whether an update mapping exists.
 */
bool BluezEvents::HasSubscription(const std::string& path) const {
    const std::lock_guard lock(mutex_);
    return subscriptions_.contains(path);
}

/**
 * @brief Dispatches the signal while keeping exceptions within the C++ boundary.
 * @param connection Bus connection delivering the signal.
 * @param sender Unique identity of the sender.
 * @param path Signal object path.
 * @param interface Interface declaring the signal.
 * @param signal Signal name.
 * @param parameters Borrowed signal tuple.
 * @param context Receiver pointer registered with GLib.
 */
void BluezEvents::Signal(
    GDBusConnection* connection,
    const char*      sender,
    const char*      path,
    const char*      interface,
    const char*      signal,
    GVariant*        parameters,
    gpointer         context) noexcept {
    (void)connection;
    (void)sender;
    (void)interface;
    try {
        static_cast<BluezEvents*>(context)->HandleSignal(path, signal, parameters);
    } catch (...) {
        // An event allocation failure cannot propagate through GLib's C callback ABI.
    }
}

/**
 * @brief Processes the BlueZ signal and routes it to the current scan or peer.
 * @param path Signal object path.
 * @param signal Signal member name.
 * @param parameters Borrowed tuple supplied by GDBus.
 */
void BluezEvents::HandleSignal(
    std::string_view path,
    std::string_view signal,
    GVariant*        parameters) {
    const std::lock_guard lock(mutex_);
    if (signal == "NameOwnerChanged") {
        ClearPeer();
        seen_.clear();
        return;
    }
    if (signal == "InterfacesAdded" &&
        g_variant_is_of_type(parameters, G_VARIANT_TYPE("(oa{sa{sv}})"))) {
        const char* device = nullptr;
        g_variant_get_child(parameters, 0, "&o", &device);
        const Variant interfaces(g_variant_get_child_value(parameters, 1), g_variant_unref);
        const Variant properties(
            g_variant_lookup_value(interfaces.get(), "org.bluez.Device1", nullptr),
            g_variant_unref);
        if (properties) {
            Observe(device);
        }
        return;
    }
    if (signal == "InterfacesRemoved" &&
        g_variant_is_of_type(parameters, G_VARIANT_TYPE("(oas)"))) {
        const char* removed = nullptr;
        g_variant_get_child(parameters, 0, "&o", &removed);
        if (peer_ == removed) {
            ClearPeer();
        }
        return;
    }
    if (signal != "PropertiesChanged" ||
        !g_variant_is_of_type(parameters, G_VARIANT_TYPE("(sa{sv}as)"))) {
        return;
    }
    const char* changedInterface = nullptr;
    g_variant_get_child(parameters, 0, "&s", &changedInterface);
    const Variant changes(g_variant_get_child_value(parameters, 1), g_variant_unref);
    if (std::string_view(changedInterface) == "org.bluez.Device1") {
        gboolean connected = TRUE;
        if (path == peer_ && g_variant_lookup(changes.get(), "Connected", "b", &connected) &&
            !connected) {
            ClearPeer();
        }
        for (const char* property :
             {"RSSI", "ManufacturerData", "ServiceData", "AdvertisingData", "TxPower", "UUIDs"}) {
            const Variant value(
                g_variant_lookup_value(changes.get(), property, nullptr), g_variant_unref);
            if (value) {
                Observe(path);
                break;
            }
        }
    } else if (std::string_view(changedInterface) == "org.bluez.GattCharacteristic1") {
        const auto subscription = subscriptions_.find(path);
        if (subscription == subscriptions_.end()) {
            return;
        }
        const Variant value(
            g_variant_lookup_value(changes.get(), "Value", G_VARIANT_TYPE("ay")), g_variant_unref);
        if (value) {
            gsize       length = 0;
            const auto* bytes  = static_cast<const std::uint8_t*>(
                g_variant_get_fixed_array(value.get(), &length, sizeof(std::uint8_t)));
            notifications_->Push(
                {subscription->second.first,
                 subscription->second.second,
                 length ? Bytes(bytes, bytes + length) : Bytes{}});
        }
    }
}

/**
 * @brief Keeps device paths only for the currently scanned controller.
 * @param path Object path included in an event.
 */
void BluezEvents::Observe(std::string_view path) {
    if (!scan_prefix_.empty() && path.starts_with(scan_prefix_)) {
        seen_.emplace(path);
    }
}

/**
 * @brief Invalidates the peer's update stream while holding the event lock.
 */
void BluezEvents::ClearPeer() {
    peer_.clear();
    subscriptions_.clear();
    notifications_->End();
}

}  // namespace XOS::Bluetooth::Detail
