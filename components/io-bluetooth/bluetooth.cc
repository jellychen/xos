/**
 * @file bluetooth.cc
 * @brief Validates and dispatches common Bluetooth client operations.
 */

#include "bluetooth.h"

#include "backend/completed-future.h"
#include "backend/native.h"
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
        return Error::INVALID_ARGUMENT;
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
        return Error::INVALID_ARGUMENT;
    }
    return session.Connect(id);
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
        auto scan = backend.Scan(duration);
        if (!scan) {
            return scan.GetError();
        }
        auto    devices  = std::move(scan).Value();
        Device* selected = nullptr;
        for (auto& device : devices) {
            if (std::find(
                    device.advertised_services_.begin(),
                    device.advertised_services_.end(),
                    service) == device.advertised_services_.end() ||
                device.id_.empty()) {
                continue;
            }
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
 * @brief Expands and validates UUIDs before executing a GATT operation.
 * @tparam F Callable accepting the backend and canonical UUIDs.
 * @param session Client session to operate on.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param operation Native action to invoke.
 * @return The GATT action result or INVALID_ARGUMENT.
 */
template <typename F>
auto WithCharacteristic(
    Session&         session,
    std::string_view serviceUuid,
    std::string_view characteristicUuid,
    F&& operation) -> std::invoke_result_t<F, Backend&, const std::string&, const std::string&> {
    const auto service        = NormalizeUuid(serviceUuid);
    const auto characteristic = NormalizeUuid(characteristicUuid);
    if (service.empty() || characteristic.empty()) {
        return Error::INVALID_ARGUMENT;
    }
    return session.Invoke(
        [&](Backend& backend) { return operation(backend, service, characteristic); });
}

/**
 * @brief Validates and transfers UUIDs into an asynchronous GATT operation.
 * @tparam F Operation callable accepting a backend and both canonical UUIDs.
 * @param session Shared session retained until the queued operation completes.
 * @param serviceUuid Service UUID in short or full form.
 * @param characteristicUuid Characteristic UUID in short or full form.
 * @param operation Callable owning any other operation inputs.
 * @return Future containing the GATT result or an immediate argument error.
 */
template <typename F>
auto SubmitCharacteristic(
    const std::shared_ptr<Session>& session,
    std::string_view                serviceUuid,
    std::string_view                characteristicUuid,
    F&&                             operation) {
    using Output = std::invoke_result_t<F&, Backend&, const std::string&, const std::string&>;
    auto service = NormalizeUuid(serviceUuid);
    auto characteristic = NormalizeUuid(characteristicUuid);
    if (service.empty() || characteristic.empty()) {
        return CompletedFuture<Output>(Error::INVALID_ARGUMENT);
    }
    return session->Submit([session,
                            service        = std::move(service),
                            characteristic = std::move(characteristic),
                            operation      = std::forward<F>(operation)]() mutable {
        return session->Invoke(
            [&](Backend& backend) { return operation(backend, service, characteristic); });
    });
}

}  // namespace
}  // namespace Detail

/**
 * @brief Creates a client using the backend selected by the build.
 */
Client::Client() : Client(Detail::CreateNativeBackend()) {
}

/**
 * @brief Creates a client taking exclusive ownership of a transport.
 * @param backend Host implementation, or null to use the default platform implementation.
 */
Client::Client(std::unique_ptr<Backend> backend)
    : session_(std::make_shared<Detail::Session>(
          backend ? std::move(backend) : Detail::CreateNativeBackend())) {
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
std::future<Result<AdapterStatus>> Client::GetStatusAsync() const {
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
std::future<Result<std::vector<Device>>> Client::ScanAsync(
    std::chrono::milliseconds duration) const {
    if (!Detail::IsValidScanDuration(duration)) {
        return Detail::CompletedFuture<Result<std::vector<Device>>>(Error::INVALID_ARGUMENT);
    }
    return session_->Submit([session = session_, duration] {
        return session->Invoke([&](Backend& backend) { return backend.Scan(duration); });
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
std::future<Action> Client::ConnectAsync(const Device& device) const {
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
        return Error::INVALID_ARGUMENT;
    }
    return Detail::ConnectToService(*session_, service, duration);
}

/**
 * @brief Queues service discovery and connection as one operation.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param duration Scan window in milliseconds.
 * @return Future containing the connected device or the failure.
 */
std::future<Result<Device>> Client::ConnectToServiceAsync(
    std::string_view          serviceUuid,
    std::chrono::milliseconds duration) const {
    auto service = Detail::NormalizeUuid(serviceUuid);
    if (service.empty() || !Detail::IsValidScanDuration(duration)) {
        return Detail::CompletedFuture<Result<Device>>(Error::INVALID_ARGUMENT);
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
std::future<Action> Client::DisconnectAsync() const {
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
std::future<Result<std::vector<Service>>> Client::GetServicesAsync() const {
    return session_->Submit([session = session_] {
        return session->Invoke([](Backend& backend) { return backend.GetServices(); });
    });
}

/**
 * @brief Reads a remote GATT characteristic.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @return The value bytes, or an error.
 */
Result<Bytes> Client::Read(std::string_view serviceUuid, std::string_view characteristicUuid)
    const {
    return Detail::WithCharacteristic(
        *session_,
        serviceUuid,
        characteristicUuid,
        [&](Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.Read(service, characteristic);
        });
}

/**
 * @brief Runs Read on a background thread with owned arguments.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @return Future containing the operation result.
 */
std::future<Result<Bytes>> Client::ReadAsync(
    std::string_view serviceUuid,
    std::string_view characteristicUuid) const {
    return Detail::SubmitCharacteristic(
        session_,
        serviceUuid,
        characteristicUuid,
        [](Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.Read(service, characteristic);
        });
}

/**
 * @brief Writes bytes to a remote GATT characteristic.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @param value Borrowed bytes. The async call copies them before returning.
 * @param mode Whether the remote device must acknowledge the write.
 * @return Success or the write failure.
 */
Action Client::Write(
    std::string_view              serviceUuid,
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    return Detail::WithCharacteristic(
        *session_,
        serviceUuid,
        characteristicUuid,
        [&](Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Runs Write on a background thread with owned arguments.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @param value Borrowed bytes. The async call copies them before returning.
 * @param mode Whether the remote device must acknowledge the write.
 * @return Future containing the operation result.
 */
std::future<Action> Client::WriteAsync(
    std::string_view              serviceUuid,
    std::string_view              characteristicUuid,
    std::span<const std::uint8_t> value,
    WriteMode                     mode) const {
    return Detail::SubmitCharacteristic(
        session_,
        serviceUuid,
        characteristicUuid,
        [value = Bytes(value.begin(), value.end()), mode](
            Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.Write(service, characteristic, value, mode);
        });
}

/**
 * @brief Enables or disables updates from a remote GATT characteristic.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @param enabled Whether future notifications should be received.
 * @return Success or an error from the subscription request.
 */
Action Client::SetNotifications(
    std::string_view serviceUuid,
    std::string_view characteristicUuid,
    bool             enabled) const {
    return Detail::WithCharacteristic(
        *session_,
        serviceUuid,
        characteristicUuid,
        [&](Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.SetNotifications(service, characteristic, enabled);
        });
}

/**
 * @brief Runs SetNotifications on a background thread with owned arguments.
 * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
 * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
 * @param enabled Whether future notifications should be received.
 * @return Future containing the operation result.
 */
std::future<Action> Client::SetNotificationsAsync(
    std::string_view serviceUuid,
    std::string_view characteristicUuid,
    bool             enabled) const {
    return Detail::SubmitCharacteristic(
        session_,
        serviceUuid,
        characteristicUuid,
        [enabled](Backend& backend, const std::string& service, const std::string& characteristic) {
            return backend.SetNotifications(service, characteristic, enabled);
        });
}

/**
 * @brief Waits for the next notification from any subscribed characteristic.
 * @param timeout Maximum wait from 0 ms to 60 seconds.
 * @return The oldest queued notification, or a timeout or disconnect error.
 */
Result<Notification> Client::WaitForNotification(std::chrono::milliseconds timeout) const {
    if (!Detail::IsValidNotificationWait(timeout)) {
        return Error::INVALID_ARGUMENT;
    }
    return session_->WaitForNotification(timeout);
}

/**
 * @brief Registers an asynchronous wait for the connection active at submission.
 * @param timeout Maximum wait from 0 ms to 60 seconds.
 * @return Future containing the operation result.
 */
std::future<Result<Notification>> Client::WaitForNotificationAsync(
    std::chrono::milliseconds timeout) const {
    if (!Detail::IsValidNotificationWait(timeout)) {
        return Detail::CompletedFuture<Result<Notification>>(Error::INVALID_ARGUMENT);
    }
    return session_->WaitForNotificationAsync(timeout);
}

}  // namespace XOS::Bluetooth
