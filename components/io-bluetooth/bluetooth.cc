/**
 * @file bluetooth.cc
 * @brief Validates and dispatches common Bluetooth client operations.
 */

#include "bluetooth.h"

#include "backend/completed-future.h"
#include "backend/session.h"
#include "backend/uuid.h"

#include <algorithm>

namespace XOS::Bluetooth {
namespace Detail {
namespace {

/**
 * @brief Caps caller-controlled scan and notification wait durations.
 */
constexpr auto kMaxWait = std::chrono::seconds(60);

/**
 * @brief Checks whether a scan has a supported duration.
 * @param duration Requested BLE discovery window in milliseconds.
 * @return Whether the window is positive and at most one minute.
 */
bool IsValidScanDuration(std::chrono::milliseconds duration) {
    return duration > std::chrono::milliseconds::zero() && duration <= kMaxWait;
}

/**
 * @brief Checks whether a notification wait has a supported duration.
 * @param timeout Requested wait in milliseconds.
 * @return Whether the wait is between zero and one minute.
 */
bool IsValidNotificationWait(std::chrono::milliseconds timeout) {
    return timeout >= std::chrono::milliseconds::zero() && timeout <= kMaxWait;
}

/**
 * @brief Validates the scan duration before starting native discovery.
 * @param session Client session to operate on.
 * @param duration Scan window in milliseconds.
 * @return Observed peripherals or an error.
 */
Result<std::vector<Device>> Scan(Session& session, std::chrono::milliseconds duration) {
    if (!IsValidScanDuration(duration)) {
        return session.InvalidArgument();
    }
    return session.Invoke([&](Backend& backend) { return backend.Scan(duration); });
}

/**
 * @brief Validates that the scanned device includes an opaque ID.
 * @param session Client session to operate on.
 * @param id Device identifier reported by scanning.
 * @return Connection result.
 */
Action Connect(Session& session, const std::string& id) {
    if (id.empty()) {
        return session.InvalidArgument();
    }
    return session.Connect(id);
}

/**
 * @brief Filters a native scan to devices advertising the chosen service.
 * @param backend Transport already serialized by the session.
 * @param service Canonical advertised service UUID.
 * @param duration Scan window in milliseconds.
 * @return Matching devices or the native scan error.
 */
Result<std::vector<Device>>
ScanForService(Backend& backend, std::string_view service, std::chrono::milliseconds duration) {
    auto scan = backend.Scan(duration);
    if (!scan) {
        return scan.GetError();
    }
    auto devices = std::move(scan).Value();
    std::erase_if(devices, [&](const Device& device) {
        const auto& services = device.advertised_services_;
        return device.id_.empty() ||
               std::find(services.begin(), services.end(), service) == services.end();
    });
    return devices;
}

/**
 * @brief Connects only when the scan found exactly one device advertising the service.
 * @param session Client session owning the scan and connection.
 * @param service Canonical advertised service UUID.
 * @param duration Scan window in milliseconds.
 * @return Connected device, a discovery error or an ambiguous match error.
 */
Result<Device>
ConnectToService(Session& session, const std::string& service, std::chrono::milliseconds duration) {
    // Reserve the backend across both steps so another scan cannot invalidate the selection.
    return session.Invoke([&](Backend& backend) -> Result<Device> {
        auto scan = ScanForService(backend, service, duration);
        if (!scan) {
            return scan.GetError();
        }
        auto    devices  = std::move(scan).Value();
        Device* selected = nullptr;
        for (auto& device : devices) {
            if (selected && selected->id_ != device.id_) {
                return Error::AMBIGUOUS;
            }
            selected = &device;
        }
        if (!selected) {
            return Error::NOT_FOUND;
        }
        const auto connected = backend.Connect(selected->id_);
        if (!connected) {
            return connected.GetError();
        }
        return std::move(*selected);
    });
}

/**
 * @brief Holds canonical UUIDs for one GATT command.
 */
struct CharacteristicPath {
    /**
     * @brief Explicit service UUID, or empty to resolve the service on the connected device.
     */
    std::string service_uuid_;
    /**
     * @brief Characteristic UUID, or empty when argument validation failed.
     */
    std::string characteristic_uuid_;
};

/**
 * @brief Parses a UUID for device-wide characteristic lookup.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Canonical characteristic path, or an empty path for malformed input.
 */
CharacteristicPath MakeCharacteristicPath(std::string_view characteristicUuid) {
    return {{}, NormalizeUuid(characteristicUuid)};
}

/**
 * @brief Parses an explicitly addressed characteristic.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Canonical path, or an empty path for malformed input.
 */
CharacteristicPath MakeCharacteristicPath(
    std::string_view serviceUuid,
    std::string_view characteristicUuid) {
    auto service = NormalizeUuid(serviceUuid);
    if (service.empty()) {
        return {};
    }
    return {std::move(service), NormalizeUuid(characteristicUuid)};
}

/**
 * @brief Finds the containing service of a globally unique characteristic UUID.
 * @param backend Transport held by the session command lock.
 * @param characteristicUuid Canonical characteristic UUID to locate.
 * @return Containing service UUID or the discovery or lookup error.
 */
Result<std::string> FindCharacteristicService(
    Backend&         backend,
    std::string_view characteristicUuid) {
    const auto services = backend.GetServices();
    if (!services) {
        return services.GetError();
    }
    const Service* match = nullptr;
    for (const auto& service : services.Value()) {
        for (const auto& characteristic : service.characteristics_) {
            if (characteristic.uuid_ != characteristicUuid) {
                continue;
            }
            // An identical UUID can also appear twice within one service instance.
            if (match) {
                return Error::AMBIGUOUS_CHARACTERISTIC;
            }
            match = &service;
        }
    }
    if (!match) {
        return Error::NOT_FOUND;
    }
    auto serviceUuid = NormalizeUuid(match->uuid_);
    if (serviceUuid.empty()) {
        return Error::SYSTEM_ERROR;
    }
    return serviceUuid;
}

/**
 * @brief Runs a GATT operation, keeping any lookup and the command under one session lock.
 * @tparam F Function accepting a transport and the service and characteristic UUIDs.
 * @param session Session that owns the active connection.
 * @param path Validated path, with an optional service UUID.
 * @param operation Native action to perform on the resolved attribute.
 * @return The native result or an argument or lookup error.
 */
template <typename F>
auto WithCharacteristic(Session& session, const CharacteristicPath& path, F&& operation)
    -> std::invoke_result_t<F&, Backend&, std::string_view, std::string_view> {
    using Output = std::invoke_result_t<F&, Backend&, std::string_view, std::string_view>;
    if (path.characteristic_uuid_.empty()) {
        return session.InvalidArgument();
    }
    return session.Invoke([&](Backend& backend) -> Output {
        if (!path.service_uuid_.empty()) {
            return std::invoke(operation, backend, path.service_uuid_, path.characteristic_uuid_);
        }
        const auto service = FindCharacteristicService(backend, path.characteristic_uuid_);
        if (!service) {
            return service.GetError();
        }
        return std::invoke(operation, backend, service.Value(), path.characteristic_uuid_);
    });
}

/**
 * @brief Queues an operation after validating and taking ownership of its UUIDs.
 * @tparam F Callable owning any other operation inputs.
 * @param session Session retained until the queued operation finishes.
 * @param path Canonical characteristic path, transferred to the queue.
 * @param operation Native action to perform on the resolved attribute.
 * @return Future holding the eventual result or an immediate argument error.
 */
template <typename F>
auto SubmitCharacteristic(
    const std::shared_ptr<Session>& session,
    CharacteristicPath&&            path,
    F&&                             operation) {
    using Output = std::invoke_result_t<F&, Backend&, std::string_view, std::string_view>;
    if (path.characteristic_uuid_.empty()) {
        return CompletedFuture<Output>(session->InvalidArgument());
    }
    return session->Submit(
        [session, path = std::move(path), operation = std::forward<F>(operation)]() mutable {
            return WithCharacteristic(*session, path, operation);
        });
}

/**
 * @brief Creates an operation that changes a characteristic's update state.
 * @param enabled True to start updates, false to stop them.
 * @return Callable carrying the requested update state.
 */
auto NotificationState(bool enabled) {
    return [enabled](Backend& backend, std::string_view service, std::string_view characteristic) {
        return backend.SetNotifications(service, characteristic, enabled);
    };
}

}  // namespace
}  // namespace Detail

/**
 * @brief Creates a client using the backend selected by the build.
 */
Client::Client() : Client(nullptr) {
}

/**
 * @brief Creates a client taking exclusive ownership of a transport.
 * @param backend Host implementation, or null to use the default platform implementation.
 */
Client::Client(std::unique_ptr<Backend> backend)
    : session_(std::make_shared<Detail::Session>(std::move(backend))) {
}

/**
 * @brief Drops the client's ownership of its session.
 */
Client::~Client() = default;

/**
 * @brief Reads the default adapter state without requesting access.
 * @return Adapter presence, power and access, or an error.
 */
Result<AdapterStatus> Client::GetStatus() const {
    return session_->Invoke([](Backend& backend) { return backend.GetStatus(); });
}

/**
 * @brief Runs GetStatus on a background thread with owned arguments.
 * @return Future containing the operation result.
 */
Future<Result<AdapterStatus>> Client::GetStatusAsync() const {
    return session_->Submit([session = session_] {
        return session->Invoke([](Backend& backend) { return backend.GetStatus(); });
    });
}

/**
 * @brief Scans for nearby Bluetooth LE advertisements.
 * @param duration Scan duration from 1 ms to 60 seconds.
 * @return The devices observed during this scan, or an error.
 */
Result<std::vector<Device>> Client::Scan(std::chrono::milliseconds duration) const {
    return Detail::Scan(*session_, duration);
}

/**
 * @brief Runs Scan on a background thread with owned arguments.
 * @param duration Scan duration from 1 ms to 60 seconds.
 * @return Future containing the operation result.
 */
Future<Result<std::vector<Device>>> Client::ScanAsync(std::chrono::milliseconds duration) const {
    if (!Detail::IsValidScanDuration(duration)) {
        return Detail::CompletedFuture<Result<std::vector<Device>>>(session_->InvalidArgument());
    }
    return session_->Submit([session = session_, duration] {
        return session->Invoke([&](Backend& backend) { return backend.Scan(duration); });
    });
}

/**
 * @brief Scans and filters the result by a Bluetooth service UUID.
 * @param serviceUuid Service UUID in short or full form.
 * @param duration Requested scan window in milliseconds.
 * @return Matching devices or a portable error.
 */
Result<std::vector<Device>> Client::ScanForService(
    std::string_view          serviceUuid,
    std::chrono::milliseconds duration) const {
    const auto service = Detail::NormalizeUuid(serviceUuid);
    if (service.empty() || !Detail::IsValidScanDuration(duration)) {
        return session_->InvalidArgument();
    }
    return session_->Invoke(
        [&](Backend& backend) { return Detail::ScanForService(backend, service, duration); });
}

/**
 * @brief Queues a BLE scan and filters the result using an owned service UUID.
 * @param serviceUuid Service UUID in short or full form.
 * @param duration Requested scan window in milliseconds.
 * @return Future for a filtered scan result or portable error.
 */
Future<Result<std::vector<Device>>> Client::ScanForServiceAsync(
    std::string_view          serviceUuid,
    std::chrono::milliseconds duration) const {
    auto service = Detail::NormalizeUuid(serviceUuid);
    if (service.empty() || !Detail::IsValidScanDuration(duration)) {
        return Detail::CompletedFuture<Result<std::vector<Device>>>(session_->InvalidArgument());
    }
    return session_->Submit([session = session_, service = std::move(service), duration] {
        return session->Invoke(
            [&](Backend& backend) { return Detail::ScanForService(backend, service, duration); });
    });
}

/**
 * @brief Connects to a device from this client's scan results.
 * @param device Scanned device to connect to. The async call copies its ID.
 * @return Success after the link is ready for GATT operations, or an error.
 */
Action Client::Connect(const Device& device) const {
    return Detail::Connect(*session_, device.id_);
}

/**
 * @brief Runs Connect on a background thread with owned arguments.
 * @param device Scanned device to connect to. The async call copies its ID.
 * @return Future containing the operation result.
 */
Future<Action> Client::ConnectAsync(const Device& device) const {
    if (!session_->CanSubmit()) {
        return Detail::CompletedFuture<Action>(Error::UNSUPPORTED);
    }
    return session_->Submit(
        [session = session_, id = device.id_] { return Detail::Connect(*session, id); });
}

/**
 * @brief Scans for and connects to the only device advertising a service.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param duration Scan window in milliseconds.
 * @return Connected device, a discovery or connection error, or AMBIGUOUS.
 */
Result<Device> Client::ConnectToService(
    std::string_view          serviceUuid,
    std::chrono::milliseconds duration) const {
    const auto service = Detail::NormalizeUuid(serviceUuid);
    if (service.empty() || !Detail::IsValidScanDuration(duration)) {
        return session_->InvalidArgument();
    }
    return Detail::ConnectToService(*session_, service, duration);
}

/**
 * @brief Queues service discovery and connection as one operation.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param duration Scan window in milliseconds.
 * @return Future containing the connected device or the failure.
 */
Future<Result<Device>> Client::ConnectToServiceAsync(
    std::string_view          serviceUuid,
    std::chrono::milliseconds duration) const {
    auto service = Detail::NormalizeUuid(serviceUuid);
    if (service.empty() || !Detail::IsValidScanDuration(duration)) {
        return Detail::CompletedFuture<Result<Device>>(session_->InvalidArgument());
    }
    return session_->Submit([session = session_, service = std::move(service), duration] {
        return Detail::ConnectToService(*session, service, duration);
    });
}

/**
 * @brief Releases this client's current connection and notification subscriptions.
 * @return Success when already disconnected or after releasing the link.
 */
Action Client::Disconnect() const {
    return session_->Disconnect();
}

/**
 * @brief Runs Disconnect on a background thread with owned arguments.
 * @return Future containing the operation result.
 */
Future<Action> Client::DisconnectAsync() const {
    return session_->Submit([session = session_] { return session->Disconnect(); });
}

/**
 * @brief Discovers services and characteristics on the connected device.
 * @return The remote GATT service list, or an error.
 */
Result<std::vector<Service>> Client::GetServices() const {
    return session_->Invoke([](Backend& backend) { return backend.GetServices(); });
}

/**
 * @brief Runs GetServices on a background thread with owned arguments.
 * @return Future containing the operation result.
 */
Future<Result<std::vector<Service>>> Client::GetServicesAsync() const {
    return session_->Submit([session = session_] {
        return session->Invoke([](Backend& backend) { return backend.GetServices(); });
    });
}

/**
 * @brief Reads a characteristic once its UUID has been resolved on the connected device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Value bytes or a lookup or read error.
 */
Result<Bytes> Client::Read(std::string_view characteristicUuid) const {
    return Detail::WithCharacteristic(
        *session_, Detail::MakeCharacteristicPath(characteristicUuid), &Backend::Read);
}

/**
 * @brief Queues a characteristic read with device-wide UUID lookup.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Future containing value bytes or an error.
 */
Future<Result<Bytes>> Client::ReadAsync(std::string_view characteristicUuid) const {
    return Detail::SubmitCharacteristic(
        session_, Detail::MakeCharacteristicPath(characteristicUuid), &Backend::Read);
}

/**
 * @brief Reads a characteristic at an explicit service and characteristic UUID pair.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Value bytes or a read error.
 */
Result<Bytes> Client::Read(std::string_view serviceUuid, std::string_view characteristicUuid)
    const {
    return Detail::WithCharacteristic(
        *session_, Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid), &Backend::Read);
}

/**
 * @brief Queues a characteristic read using an explicit UUID pair.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Future containing value bytes or a read error.
 */
Future<Result<Bytes>> Client::ReadAsync(
    std::string_view serviceUuid,
    std::string_view characteristicUuid) const {
    return Detail::SubmitCharacteristic(
        session_, Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid), &Backend::Read);
}

/**
 * @brief Writes to a characteristic identified by its unique UUID on the connected device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param value Bytes borrowed for the duration of the call.
 * @param mode Whether the device must acknowledge the write.
 * @return The lookup or write result.
 */
Action Client::Write(
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    return Detail::WithCharacteristic(
        *session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        [value, mode](Backend& backend, std::string_view service, std::string_view characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Queues a write to a characteristic by its unique UUID on the device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param value Bytes copied before the call returns.
 * @param mode Whether the device must acknowledge the write.
 * @return Future containing the lookup or write result.
 */
Future<Action> Client::WriteAsync(
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    if (!session_->CanSubmit()) {
        return Detail::CompletedFuture<Action>(Error::UNSUPPORTED);
    }
    return Detail::SubmitCharacteristic(
        session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        [value = Bytes(value.begin(), value.end()), mode](
            Backend& backend, std::string_view service, std::string_view characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Writes bytes to an explicitly addressed characteristic.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param value Bytes borrowed for the duration of the call.
 * @param mode Whether the device must acknowledge the write.
 * @return Write result.
 */
Action Client::Write(
    std::string_view              serviceUuid,
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    return Detail::WithCharacteristic(
        *session_,
        Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid),
        [value, mode](Backend& backend, std::string_view service, std::string_view characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Queues an explicitly addressed GATT write with owned bytes.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param value Bytes copied before the call returns.
 * @param mode Whether the device must acknowledge the write.
 * @return Future containing the write result.
 */
Future<Action> Client::WriteAsync(
    std::string_view              serviceUuid,
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    if (!session_->CanSubmit()) {
        return Detail::CompletedFuture<Action>(Error::UNSUPPORTED);
    }
    return Detail::SubmitCharacteristic(
        session_,
        Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid),
        [value = Bytes(value.begin(), value.end()), mode](
            Backend& backend, std::string_view service, std::string_view characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Changes the update state of an explicitly addressed characteristic.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param enabled Whether future notifications should be received.
 * @return Subscription result.
 */
Action Client::SetNotifications(
    std::string_view serviceUuid,
    std::string_view characteristicUuid,
    bool             enabled) const {
    return Detail::WithCharacteristic(
        *session_,
        Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid),
        Detail::NotificationState(enabled));
}

/**
 * @brief Queues a change to the update state of an explicitly addressed characteristic.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param enabled Whether future notifications should be received.
 * @return Future containing the subscription result.
 */
Future<Action> Client::SetNotificationsAsync(
    std::string_view serviceUuid,
    std::string_view characteristicUuid,
    bool             enabled) const {
    return Detail::SubmitCharacteristic(
        session_,
        Detail::MakeCharacteristicPath(serviceUuid, characteristicUuid),
        Detail::NotificationState(enabled));
}

/**
 * @brief Subscribes to updates from a characteristic by its unique UUID on the device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Lookup or subscription result.
 */
Action Client::Subscribe(std::string_view characteristicUuid) const {
    return Detail::WithCharacteristic(
        *session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        Detail::NotificationState(true));
}

/**
 * @brief Queues a subscription by a UUID unique on the device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Future containing the lookup or subscription result.
 */
Future<Action> Client::SubscribeAsync(std::string_view characteristicUuid) const {
    return Detail::SubmitCharacteristic(
        session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        Detail::NotificationState(true));
}

/**
 * @brief Stops receiving updates by a UUID unique on the device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Lookup or unsubscription result.
 */
Action Client::Unsubscribe(std::string_view characteristicUuid) const {
    return Detail::WithCharacteristic(
        *session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        Detail::NotificationState(false));
}

/**
 * @brief Queues an unsubscription by a UUID unique on the device.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @return Future containing the lookup or unsubscription result.
 */
Future<Action> Client::UnsubscribeAsync(std::string_view characteristicUuid) const {
    return Detail::SubmitCharacteristic(
        session_,
        Detail::MakeCharacteristicPath(characteristicUuid),
        Detail::NotificationState(false));
}

/**
 * @brief Waits for the next notification from any subscribed characteristic.
 * @param timeout Maximum wait from 0 ms to 60 seconds.
 * @return The oldest queued notification, or a timeout or disconnect error.
 */
Result<Notification> Client::WaitForNotification(std::chrono::milliseconds timeout) const {
    if (!Detail::IsValidNotificationWait(timeout)) {
        return session_->InvalidArgument();
    }
    return session_->WaitForNotification(timeout);
}

/**
 * @brief Registers an asynchronous wait for the connection active at submission.
 * @param timeout Maximum wait from 0 ms to 60 seconds.
 * @return Future containing the operation result.
 */
Future<Result<Notification>> Client::WaitForNotificationAsync(
    std::chrono::milliseconds timeout) const {
    if (!Detail::IsValidNotificationWait(timeout)) {
        return Detail::CompletedFuture<Result<Notification>>(session_->InvalidArgument());
    }
    return session_->WaitForNotificationAsync(timeout);
}

}  // namespace XOS::Bluetooth
