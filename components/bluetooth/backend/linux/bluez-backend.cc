/**
 * @file bluez-backend.cc
 * @brief Implements Bluetooth LE central operations using the BlueZ D-Bus API.
 */

#include "../native.h"

#include "../uuid.h"
#include "bluez-events.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Native BlueZ interface names used by the client.
 */
constexpr const char* kAdapter        = "org.bluez.Adapter1";
constexpr const char* kDevice         = "org.bluez.Device1";
constexpr const char* kService        = "org.bluez.GattService1";
constexpr const char* kCharacteristic = "org.bluez.GattCharacteristic1";
constexpr const char* kProperties     = "org.freedesktop.DBus.Properties";

/**
 * @brief Standard method timeout, connection timeout and discovery window in milliseconds.
 */
constexpr int  kCallTimeout    = 4000;
constexpr int  kConnectTimeout = 12000;
constexpr auto kResolveTimeout = std::chrono::seconds(10);

/**
 * @brief Owns an allocated GVariant, error, native string or bus connection.
 */
using Variant    = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
using BusError   = std::unique_ptr<GError, decltype(&g_error_free)>;
using String     = std::unique_ptr<gchar, decltype(&g_free)>;
using Connection = std::unique_ptr<GDBusConnection, decltype(&g_object_unref)>;

/**
 * @brief Normalizes D-Bus and remote BlueZ errors into portable failures.
 * @param failure Error received from a failed D-Bus call.
 * @return A Bluetooth result code.
 */
Error MapError(const GError* failure) {
    if (!failure) {
        return Error::SYSTEM_ERROR;
    }
    if (g_error_matches(failure, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
        g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_NO_REPLY)) {
        return Error::TIMEOUT;
    }
    if (g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED) ||
        g_error_matches(failure, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED)) {
        return Error::PERMISSION_DENIED;
    }
    const String           remote(g_dbus_error_get_remote_error(failure), g_free);
    const std::string_view name = remote ? remote.get() : "";
    if (name == "org.bluez.Error.NotReady") {
        return Error::POWERED_OFF;
    }
    if (name == "org.bluez.Error.NotConnected") {
        return Error::DISCONNECTED;
    }
    if (name == "org.bluez.Error.NotAuthorized" || name == "org.bluez.Error.AuthenticationFailed" ||
        name == "org.bluez.Error.AuthenticationRejected") {
        return Error::PERMISSION_DENIED;
    }
    if (name == "org.bluez.Error.NotSupported" ||
        name == "org.freedesktop.DBus.Error.ServiceUnknown" ||
        name == "org.freedesktop.DBus.Error.NameHasNoOwner") {
        return Error::UNSUPPORTED;
    }
    if (name == "org.bluez.Error.InProgress" || name == "org.bluez.Error.AlreadyConnected") {
        return Error::BUSY;
    }
    if (name == "org.freedesktop.DBus.Error.UnknownObject" ||
        name == "org.bluez.Error.DoesNotExist") {
        return Error::NOT_FOUND;
    }
    if (name == "org.bluez.Error.InvalidValueLength" ||
        name == "org.bluez.Error.InvalidArguments") {
        return Error::INVALID_ARGUMENT;
    }
    if (name == "org.bluez.Error.NotPermitted") {
        return Error::DEVICE_REJECTED;
    }
    return Error::SYSTEM_ERROR;
}

/**
 * @brief Reads text or an object path from a BlueZ property map.
 * @param properties Borrowed a{sv} dictionary.
 * @param key Property to read.
 * @param format Expected format string including the borrowed-data marker.
 * @return View valid for the lifetime of the property dictionary.
 */
std::string_view GetString(GVariant* properties, const char* key, const char* format = "&s") {
    const char* value = nullptr;
    return g_variant_lookup(properties, key, format, &value) ? value : "";
}

/**
 * @brief Reads a BlueZ boolean property without assuming missing properties are false.
 * @param properties Borrowed a{sv} dictionary.
 * @param key Property to read.
 * @return Boolean value when present and of the expected type.
 */
std::optional<bool> GetBoolean(GVariant* properties, const char* key) {
    gboolean value = FALSE;
    if (!g_variant_lookup(properties, key, "b", &value)) {
        return std::nullopt;
    }
    return value != FALSE;
}

/**
 * @brief Visits each object exposing a specified BlueZ interface.
 * @tparam F Callable accepting an object path and property dictionary.
 * @param objects Borrowed object listing returned by ObjectManager.
 * @param interface Interface whose instances should be visited.
 * @param visit Callback to run for each matching object.
 */
template <typename F>
void ForEach(GVariant* objects, const char* interface, F&& visit) {
    GVariantIter iterator;
    g_variant_iter_init(&iterator, objects);
    const char* path       = nullptr;
    GVariant*   interfaces = nullptr;
    while (g_variant_iter_next(&iterator, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        const Variant entry(interfaces, g_variant_unref);
        const Variant properties(
            g_variant_lookup_value(entry.get(), interface, G_VARIANT_TYPE("a{sv}")),
            g_variant_unref);
        if (properties) {
            visit(path, properties.get());
        }
    }
}

/**
 * @brief Decodes the device identity and advertised metadata from BlueZ properties.
 * @param path Device object path on the current bus.
 * @param properties Bluetooth device properties.
 * @return An owned scan result.
 */
Device DescribeDevice(const char* path, GVariant* properties) {
    Device device;
    device.id_   = path;
    device.name_ = GetString(properties, "Name");
    gint16 rssi  = 0;
    if (g_variant_lookup(properties, "RSSI", "n", &rssi)) {
        device.rssi_ = rssi;
    }
    const Variant uuids(
        g_variant_lookup_value(properties, "UUIDs", G_VARIANT_TYPE("as")), g_variant_unref);
    if (uuids) {
        GVariantIter iterator;
        g_variant_iter_init(&iterator, uuids.get());
        const char* uuid = nullptr;
        while (g_variant_iter_next(&iterator, "&s", &uuid)) {
            auto value = NormalizeUuid(uuid);
            if (!value.empty()) {
                device.advertised_services_.push_back(std::move(value));
            }
        }
    }
    return device;
}

/**
 * @brief Decodes a characteristic's ID and supported operations from BlueZ.
 * @param properties Characteristic properties returned by ObjectManager.
 * @return Characteristic capabilities.
 */
Characteristic DescribeCharacteristic(GVariant* properties) {
    Characteristic characteristic;
    characteristic.uuid_ = NormalizeUuid(GetString(properties, "UUID"));
    const Variant flags(
        g_variant_lookup_value(properties, "Flags", G_VARIANT_TYPE("as")), g_variant_unref);
    if (flags) {
        GVariantIter iterator;
        g_variant_iter_init(&iterator, flags.get());
        const char* token = nullptr;
        while (g_variant_iter_next(&iterator, "&s", &token)) {
            const std::string_view flag(token);
            characteristic.can_read_ |= flag == "read";
            characteristic.can_write_ |= flag == "write";
            characteristic.can_write_without_response_ |= flag == "write-without-response";
            characteristic.can_notify_ |= flag == "notify";
            characteristic.can_indicate_ |= flag == "indicate";
        }
    }
    return characteristic;
}

/**
 * @brief Supplies native scan and GATT operations over one private D-Bus connection.
 */
class BluezBackend final : public Backend {
public:

    /**
     * @brief Disconnects the active peer and closes this session's BlueZ connection.
     */
    ~BluezBackend() override {
        if (bus_) {
            if (const auto disconnected = Disconnect(); !disconnected) {
                // Release the private sender even if BlueZ could not tear down the link.
                CloseBus();
            }
        }
    }

    /**
     * @brief Reads the selected controller's presence and power state.
     * @return Adapter snapshot or system bus failure.
     */
    Result<AdapterStatus> GetStatus() override {
        auto listing = Objects();
        if (!listing) {
            if (listing.GetError() == Error::PERMISSION_DENIED) {
                return AdapterStatus{.access_ = Access::DENIED};
            }
            return listing.GetError();
        }
        const auto adapter = DefaultAdapter(listing.Value().get());
        if (adapter.empty()) {
            return AdapterStatus{.presence_ = Presence::ABSENT};
        }
        AdapterStatus status{.presence_ = Presence::PRESENT, .access_ = Access::ALLOWED};
        ForEach(listing.Value().get(), kAdapter, [&](const char* path, GVariant* props) {
            if (adapter == path) {
                const auto powered = GetBoolean(props, "Powered");
                if (powered) {
                    status.power_ = *powered ? Power::ON : Power::OFF;
                }
            }
        });
        return status;
    }

    /**
     * @brief Starts LE discovery and returns only devices observed during the current window.
     * @param duration Scan duration in milliseconds.
     * @return Recent advertisements or a discovery failure.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        auto objects = Objects();
        if (!objects) {
            return objects.GetError();
        }
        const auto adapter = DefaultAdapter(objects.Value().get());
        if (adapter.empty()) {
            return Error::NO_ADAPTER;
        }
        GVariantBuilder filter;
        g_variant_builder_init(&filter, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&filter, "{sv}", "Transport", g_variant_new_string("le"));
        g_variant_builder_add(&filter, "{sv}", "DuplicateData", g_variant_new_boolean(TRUE));
        const auto filtered =
            Call(adapter, kAdapter, "SetDiscoveryFilter", g_variant_new("(a{sv})", &filter));
        if (!filtered) {
            return filtered.GetError();
        }
        events_->BeginScan(adapter);
        const auto started = Call(adapter, kAdapter, "StartDiscovery");
        if (!started) {
            (void)events_->EndScan();
            if (started.GetError() == Error::TIMEOUT) {
                (void)Call(adapter, kAdapter, "StopDiscovery");
            }
            return started.GetError();
        }
        std::this_thread::sleep_for(duration);
        auto       seen     = events_->EndScan();
        auto       snapshot = Objects();
        const auto stopped  = Call(adapter, kAdapter, "StopDiscovery");
        if (!stopped) {
            // Releasing the sender stops its discovery unless it also owns a live GATT session.
            if (peer_.empty()) {
                CloseBus();
            }
            return stopped.GetError();
        }
        if (!snapshot) {
            return snapshot.GetError();
        }
        std::vector<Device> devices;
        ForEach(snapshot.Value().get(), kDevice, [&](const char* path, GVariant* props) {
            if (seen.contains(path)) {
                devices.push_back(DescribeDevice(path, props));
            }
        });
        discovered_ = std::move(seen);
        return devices;
    }

    /**
     * @brief Establishes a GATT link to a device retained from the last scan.
     * @param deviceId BlueZ device path from the scan result.
     * @return Connection result.
     */
    Action Connect(const std::string& deviceId) override {
        if (!discovered_.contains(deviceId)) {
            return Error::NOT_FOUND;
        }
        const auto initialized = OpenBus();
        if (!initialized) {
            return initialized.GetError();
        }
        if (!peer_.empty() && events_->HasPeer()) {
            return peer_ == deviceId ? Action(std::monostate{}) : Action(Error::BUSY);
        }
        const auto oldState = Properties(deviceId, kDevice);
        if (!oldState) {
            return oldState.GetError();
        }
        const bool alreadyConnected =
            GetBoolean(oldState.Value().get(), "Connected").value_or(false);
        if (!alreadyConnected) {
            auto connected = Call(deviceId, kDevice, "Connect", nullptr, kConnectTimeout);
            if (!connected) {
                if (connected.GetError() == Error::TIMEOUT) {
                    // Cancel timed-out native connection attempts before exposing the error.
                    (void)Call(deviceId, kDevice, "Disconnect");
                }
                return connected.GetError();
            }
        }
        peer_      = deviceId;
        owns_link_ = !alreadyConnected;
        events_->SetPeer(peer_);
        const auto current = Properties(peer_, kDevice);
        if (!current || !GetBoolean(current.Value().get(), "Connected").value_or(false)) {
            (void)Disconnect();
            return current ? Error::DISCONNECTED : current.GetError();
        }
        return std::monostate{};
    }

    /**
     * @brief Releases the current link and notifications owned by the session.
     * @return Disconnect result, including success when already disconnected.
     */
    Action Disconnect() override {
        Action result(std::monostate{});
        if (bus_ && !peer_.empty() && owns_link_) {
            const auto disconnected = Call(peer_, kDevice, "Disconnect");
            if (!disconnected && disconnected.GetError() != Error::DISCONNECTED &&
                disconnected.GetError() != Error::NOT_FOUND) {
                result = disconnected.GetError();
            }
        }
        if (result) {
            CloseBus();
        }
        return result;
    }

    /**
     * @brief Reads the peer's resolved GATT tree.
     * @return Services with their characteristics, or a GATT failure.
     */
    Result<std::vector<Service>> GetServices() override {
        auto objects = GattObjects();
        if (!objects) {
            return objects.GetError();
        }
        std::vector<Service>                    services;
        std::map<std::string_view, std::size_t> positions;
        ForEach(objects.Value().get(), kService, [&](const char* path, GVariant* props) {
            if (GetString(props, "Device", "&o") == peer_) {
                positions.emplace(path, services.size());
                services.push_back({NormalizeUuid(GetString(props, "UUID")), {}});
            }
        });
        ForEach(objects.Value().get(), kCharacteristic, [&](const char*, GVariant* props) {
            const auto found = positions.find(GetString(props, "Service", "&o"));
            if (found != positions.end()) {
                services[found->second].characteristics_.push_back(DescribeCharacteristic(props));
            }
        });
        return services;
    }

    /**
     * @brief Issues a BlueZ ReadValue request on the selected attribute.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @return GATT characteristic data or a read failure.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        auto found = FindCharacteristic(serviceUuid, characteristicUuid);
        if (!found) {
            return found.GetError();
        }
        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
        const auto response = Call(
            found.Value(),
            kCharacteristic,
            "ReadValue",
            g_variant_new("(a{sv})", &options),
            kCallTimeout,
            G_VARIANT_TYPE("(ay)"));
        if (!response) {
            return response.GetError();
        }
        const Variant value(g_variant_get_child_value(response.Value().get(), 0), g_variant_unref);
        gsize         length = 0;
        const auto*   bytes  = static_cast<const std::uint8_t*>(
            g_variant_get_fixed_array(value.get(), &length, sizeof(std::uint8_t)));
        return length ? Bytes(bytes, bytes + length) : Bytes{};
    }

    /**
     * @brief Issues a characteristic write using BlueZ's request or command mode.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param value Payload borrowed for this call.
     * @param mode Write acknowledgment mode.
     * @return Write result.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        auto found = FindCharacteristic(serviceUuid, characteristicUuid);
        if (!found) {
            return found.GetError();
        }
        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(
            &options,
            "{sv}",
            "type",
            g_variant_new_string(mode == WriteMode::WITH_RESPONSE ? "request" : "command"));
        GVariant* bytes = g_variant_new_fixed_array(
            G_VARIANT_TYPE_BYTE, value.data(), value.size(), sizeof(std::uint8_t));
        const auto result = Call(
            found.Value(),
            kCharacteristic,
            "WriteValue",
            g_variant_new("(@aya{sv})", bytes, &options));
        return result ? Action(std::monostate{}) : Action(result.GetError());
    }

    /**
     * @brief Starts or stops notifications for an attribute on the private D-Bus connection.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param enabled Desired subscription state.
     * @return Subscription result.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        auto found = FindCharacteristic(serviceUuid, characteristicUuid);
        if (!found) {
            return found.GetError();
        }
        if (!events_->HasPeer()) {
            return Error::DISCONNECTED;
        }
        const auto& path = found.Value();
        if (events_->HasSubscription(path) == enabled) {
            return std::monostate{};
        }
        if (enabled) {
            events_->AddSubscription(path, serviceUuid, characteristicUuid);
        }
        const auto result = Call(path, kCharacteristic, enabled ? "StartNotify" : "StopNotify");
        if ((enabled && !result) || (!enabled && result)) {
            events_->RemoveSubscription(path);
        }
        return result ? Action(std::monostate{}) : Action(result.GetError());
    }

private:

    /**
     * @brief Opens a private connection so BlueZ can scope scans and subscriptions to a session.
     * @return Connection status.
     */
    Action OpenBus() {
        if (bus_ && !g_dbus_connection_is_closed(bus_.get())) {
            return std::monostate{};
        }
        CloseBus();
        GError*      error = nullptr;
        const String address(
            g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM, nullptr, &error), g_free);
        if (!address) {
            const BusError failure(error, g_error_free);
            return MapError(failure.get());
        }
        const auto flags = static_cast<GDBusConnectionFlags>(
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
        Connection connected(
            g_dbus_connection_new_for_address_sync(address.get(), flags, nullptr, nullptr, &error),
            g_object_unref);
        if (!connected) {
            const BusError failure(error, g_error_free);
            return MapError(failure.get());
        }
        g_dbus_connection_set_exit_on_close(connected.get(), FALSE);
        events_ = std::make_unique<BluezEvents>(connected.get(), NotificationSink());
        bus_    = std::move(connected);
        return std::monostate{};
    }

    /**
     * @brief Releases native subscriptions and this session's sender identity.
     */
    void CloseBus() {
        ReportDisconnected();
        events_.reset();
        if (bus_ && !g_dbus_connection_is_closed(bus_.get())) {
            g_dbus_connection_close_sync(bus_.get(), nullptr, nullptr);
        }
        bus_.reset();
        peer_.clear();
        owns_link_ = false;
    }

    /**
     * @brief Calls a typed BlueZ D-Bus method with a finite deadline.
     * @param path Object path targeted by the method.
     * @param interface Interface declaring the method.
     * @param method BlueZ method name.
     * @param arguments Floating parameter tuple consumed by GLib, or null.
     * @param timeout Upper wait bound in milliseconds.
     * @param reply Native type of the expected reply tuple.
     * @return Owned method reply or a portable error.
     */
    Result<Variant> Call(
        const std::string&  path,
        const char*         interface,
        const char*         method,
        GVariant*           arguments = nullptr,
        int                 timeout   = kCallTimeout,
        const GVariantType* reply     = G_VARIANT_TYPE_UNIT) {
        GError* error = nullptr;
        Variant output(
            g_dbus_connection_call_sync(
                bus_.get(),
                "org.bluez",
                path.c_str(),
                interface,
                method,
                arguments,
                reply,
                G_DBUS_CALL_FLAGS_NONE,
                timeout,
                nullptr,
                &error),
            g_variant_unref);
        if (!output) {
            const BusError failure(error, g_error_free);
            return MapError(failure.get());
        }
        return output;
    }

    /**
     * @brief Reads the BlueZ object graph over the system bus.
     * @return Owned object dictionary or the connection failure.
     */
    Result<Variant> Objects() {
        const auto ready = OpenBus();
        if (!ready) {
            return ready.GetError();
        }
        const auto reply = Call(
            "/",
            "org.freedesktop.DBus.ObjectManager",
            "GetManagedObjects",
            nullptr,
            kCallTimeout,
            G_VARIANT_TYPE("(a{oa{sa{sv}}})"));
        if (!reply) {
            return reply.GetError();
        }
        return Variant(g_variant_get_child_value(reply.Value().get(), 0), g_variant_unref);
    }

    /**
     * @brief Reads properties for one BlueZ interface.
     * @param path Object path hosting the interface.
     * @param interface Interface whose properties to read.
     * @param timeout Maximum wait in milliseconds.
     * @return Owned property dictionary or a D-Bus error.
     */
    Result<Variant>
    Properties(const std::string& path, const char* interface, int timeout = kCallTimeout) {
        const auto reply = Call(
            path,
            kProperties,
            "GetAll",
            g_variant_new("(s)", interface),
            timeout,
            G_VARIANT_TYPE("(a{sv})"));
        if (!reply) {
            return reply.GetError();
        }
        return Variant(g_variant_get_child_value(reply.Value().get(), 0), g_variant_unref);
    }

    /**
     * @brief Finds a default adapter, preferring a powered controller and stable path order.
     * @param objects Borrowed BlueZ object graph.
     * @return Selected adapter path or an empty string when none is available.
     */
    static std::string DefaultAdapter(GVariant* objects) {
        std::string selected;
        bool        powered = false;
        ForEach(objects, kAdapter, [&](const char* path, GVariant* props) {
            const bool available = GetBoolean(props, "Powered").value_or(false);
            if (selected.empty() || (available && !powered) ||
                (available == powered && path < selected)) {
                selected = path;
                powered  = available;
            }
        });
        return selected;
    }

    /**
     * @brief Waits for BlueZ to resolve remote services and takes an object snapshot.
     * @return GATT object graph, disconnection or timeout.
     */
    Result<Variant> GattObjects() {
        if (!bus_ || peer_.empty() || !events_->HasPeer()) {
            return Error::DISCONNECTED;
        }
        const auto deadline = std::chrono::steady_clock::now() + kResolveTimeout;
        // BlueZ returns device properties in the same snapshot as its GATT objects.
        // Once discovery is complete, a separate GetAll round trip is unnecessary.
        auto snapshot = Objects();
        if (!snapshot) {
            return snapshot.GetError();
        }
        bool connected = false;
        bool resolved  = false;
        ForEach(snapshot.Value().get(), kDevice, [&](const char* path, GVariant* properties) {
            if (peer_ == path) {
                connected = GetBoolean(properties, "Connected").value_or(false);
                resolved  = GetBoolean(properties, "ServicesResolved").value_or(false);
            }
        });
        if (!connected || !events_->HasPeer()) {
            events_->SetPeer({});
            return Error::DISCONNECTED;
        }
        if (resolved) {
            return snapshot;
        }

        // During discovery, poll the small device property set instead of refetching the tree.
        while (events_->HasPeer()) {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            if (remaining.count() <= 0) {
                return Error::TIMEOUT;
            }
            const auto props = Properties(
                peer_,
                kDevice,
                static_cast<int>(std::min<std::int64_t>(remaining.count(), kCallTimeout)));
            if (!props) {
                return props.GetError();
            }
            if (!GetBoolean(props.Value().get(), "Connected").value_or(false)) {
                events_->SetPeer({});
                return Error::DISCONNECTED;
            }
            if (GetBoolean(props.Value().get(), "ServicesResolved").value_or(false)) {
                return Objects();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return Error::DISCONNECTED;
    }

    /**
     * @brief Resolves a characteristic UUID beneath the active device's matching service.
     * @param serviceUuid Canonical UUID of the containing service.
     * @param characteristicUuid Canonical UUID of the target characteristic.
     * @return Native attribute path, GATT discovery error or NOT_FOUND.
     */
    Result<std::string> FindCharacteristic(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) {
        auto objects = GattObjects();
        if (!objects) {
            return objects.GetError();
        }
        std::set<std::string_view> services;
        ForEach(objects.Value().get(), kService, [&](const char* path, GVariant* props) {
            if (GetString(props, "Device", "&o") == peer_ &&
                GetString(props, "UUID") == serviceUuid) {
                services.emplace(path);
            }
        });
        std::string found;
        ForEach(objects.Value().get(), kCharacteristic, [&](const char* path, GVariant* props) {
            if (services.contains(GetString(props, "Service", "&o")) &&
                GetString(props, "UUID") == characteristicUuid && (found.empty() || path < found)) {
                found = path;
            }
        });
        if (found.empty()) {
            return Error::NOT_FOUND;
        }
        return found;
    }

    /**
     * @brief Owns the private connection used for this session's native method calls.
     */
    Connection bus_{nullptr, g_object_unref};
    /**
     * @brief Receives BlueZ events until the private connection is closed.
     */
    std::unique_ptr<BluezEvents> events_;
    /**
     * @brief Last scan's device paths and this session's active peer path.
     */
    std::set<std::string> discovered_;
    std::string           peer_;
    /**
     * @brief Whether this client established the ACL link itself.
     */
    bool owns_link_ = false;
};

}  // namespace

/**
 * @brief Creates a BlueZ session without opening the system bus.
 * @return An owned Linux Bluetooth backend.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<BluezBackend>();
}

}  // namespace XOS::Bluetooth::Detail
