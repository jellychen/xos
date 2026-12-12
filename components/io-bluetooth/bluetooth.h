/**
 * @file bluetooth.h
 * @brief Declares the synchronous and asynchronous Bluetooth LE client.
 */

#ifndef XOS_IO_BLUETOOTH_BLUETOOTH_H
#define XOS_IO_BLUETOOTH_BLUETOOTH_H

#include "device.h"
#include "future.h"
#include "notification.h"
#include "result.h"
#include "service.h"
#include "status.h"
#include "system-support.h"
#include "write-mode.h"

#include <chrono>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>

namespace XOS::Bluetooth {

class Backend;

namespace Detail {
class Session;
}

/**
 * @brief Owns one Bluetooth LE client session and one remote GATT connection.
 * @details Commands serialize within the session. Admitted async commands execute in submission
 * order on one worker thread. Synchronous calls run on the caller's thread. Await an async command
 * before starting a dependent synchronous command. Notification waits remain independent.
 * Admitted async commands retain the session. Ending the session completes pending
 * notification waits with DISCONNECTED. Without a system backend, the default client returns
 * UNSUPPORTED immediately for every operation. No Bluetooth worker is started in that case.
 */
class Client {
public:

    /**
     * @brief Creates a session using the system's default Bluetooth adapter.
     */
    Client();

    /**
     * @brief Takes ownership of a host-provided Bluetooth transport.
     * @param backend Transport implementation, or null to use the default.
     */
    explicit Client(std::unique_ptr<Backend> backend);

    /**
     * @brief Releases the session when its last outstanding operation finishes.
     */
    ~Client();

    Client(const Client&)            = delete;
    Client& operator=(const Client&) = delete;

    /**
     * @brief Reads the default adapter state without requesting access.
     * @return Adapter presence, power and access, or an error.
     */
    [[nodiscard]] Result<AdapterStatus> GetStatus() const;

    /**
     * @brief Queues a read of the adapter state.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Result<AdapterStatus>> GetStatusAsync() const;

    /**
     * @brief Scans for nearby Bluetooth LE advertisements.
     * @param duration Scan duration from 1 ms to 60 seconds.
     * @return The devices observed during this scan, or an error.
     */
    [[nodiscard]] Result<std::vector<Device>> Scan(
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Queues an LE scan.
     * @param duration Scan duration from 1 ms to 60 seconds.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Result<std::vector<Device>>> ScanAsync(
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Lists nearby devices advertising the requested service.
     * @param serviceUuid Advertised UUID in 16-, 32- or 128-bit form.
     * @param duration Scan window in milliseconds, from 1 ms to 60 seconds.
     * @return Matching devices, an empty list if none match, or a scan failure.
     */
    [[nodiscard]] Result<std::vector<Device>> ScanForService(
        std::string_view          serviceUuid,
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Queues a scan for devices advertising the requested service.
     * @param serviceUuid Advertised UUID in 16-, 32- or 128-bit form.
     * @param duration Scan window in milliseconds, from 1 ms to 60 seconds.
     * @return Future containing matching devices or a scan failure.
     */
    [[nodiscard]] Future<Result<std::vector<Device>>> ScanForServiceAsync(
        std::string_view          serviceUuid,
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Connects to a device from this client's scan results.
     * @param device Scanned device to connect to. The async call copies its ID.
     * @return Success after the link is ready for GATT operations, or an error.
     */
    [[nodiscard]] Action Connect(const Device& device) const;

    /**
     * @brief Queues a connection request.
     * @param device Scanned device to connect to. The async call copies its ID.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Action> ConnectAsync(const Device& device) const;

    /**
     * @brief Scans for and connects to the only device advertising the given service.
     * @param serviceUuid Advertised service UUID in 16-, 32- or 128-bit form.
     * @param duration Scan duration from 1 ms to 60 seconds.
     * @return Connected device or an error, including AMBIGUOUS when multiple devices match.
     */
    [[nodiscard]] Result<Device> ConnectToService(
        std::string_view          serviceUuid,
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Queues a service scan and connection as one command.
     * @param serviceUuid Advertised service UUID in 16-, 32- or 128-bit form.
     * @param duration Scan duration from 1 ms to 60 seconds.
     * @return Future containing the connected device or an error.
     */
    [[nodiscard]] Future<Result<Device>> ConnectToServiceAsync(
        std::string_view          serviceUuid,
        std::chrono::milliseconds duration = std::chrono::seconds(3)) const;

    /**
     * @brief Releases this client's current connection and notification subscriptions.
     * @return Success when already disconnected or after releasing the link.
     */
    [[nodiscard]] Action Disconnect() const;

    /**
     * @brief Queues a disconnection request.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Action> DisconnectAsync() const;

    /**
     * @brief Discovers services and characteristics on the connected device.
     * @return The remote GATT service list, or an error.
     */
    [[nodiscard]] Result<std::vector<Service>> GetServices() const;

    /**
     * @brief Queues discovery of the remote GATT tree.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Result<std::vector<Service>>> GetServicesAsync() const;

    /**
     * @brief Reads a characteristic by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Value bytes, a lookup error, or an error from the read.
     */
    [[nodiscard]] Result<Bytes> Read(std::string_view characteristicUuid) const;

    /**
     * @brief Queues a read of a characteristic by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Future containing the value or lookup or read error.
     */
    [[nodiscard]] Future<Result<Bytes>> ReadAsync(std::string_view characteristicUuid) const;

    /**
     * @brief Reads a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @return The value bytes, or an error.
     */
    [[nodiscard]] Result<Bytes> Read(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const;

    /**
     * @brief Queues a characteristic read.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Result<Bytes>> ReadAsync(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const;

    /**
     * @brief Writes bytes to a characteristic by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @param value Bytes borrowed for the duration of this call.
     * @param mode Whether the device must acknowledge the write.
     * @return Success or a lookup or write error.
     */
    [[nodiscard]] Action Write(
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode = WriteMode::WITH_RESPONSE) const;

    /**
     * @brief Writes a literal list of bytes to a uniquely identified characteristic.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @param value Literal bytes to write.
     * @param mode Whether the device must acknowledge the write.
     * @return Success or a lookup or write error.
     */
    [[nodiscard]] Action Write(
        std::string_view                    characteristicUuid,
        std::initializer_list<std::uint8_t> value,
        WriteMode                           mode = WriteMode::WITH_RESPONSE) const {
        return Write(
            characteristicUuid, std::span<const std::uint8_t>(value.begin(), value.size()), mode);
    }

    /**
     * @brief Queues a write by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @param value Bytes copied before the call returns.
     * @param mode Whether the device must acknowledge the write.
     * @return Future containing the lookup and write result.
     */
    [[nodiscard]] Future<Action> WriteAsync(
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode = WriteMode::WITH_RESPONSE) const;

    /**
     * @brief Copies a literal byte list and queues a characteristic write.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @param value Literal bytes to copy before the call returns.
     * @param mode Whether the device must acknowledge the write.
     * @return Future containing the lookup and write result.
     */
    [[nodiscard]] Future<Action> WriteAsync(
        std::string_view                    characteristicUuid,
        std::initializer_list<std::uint8_t> value,
        WriteMode                           mode = WriteMode::WITH_RESPONSE) const {
        return WriteAsync(
            characteristicUuid, std::span<const std::uint8_t>(value.begin(), value.size()), mode);
    }

    /**
     * @brief Writes bytes to a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param value Borrowed bytes. The async call copies them before returning.
     * @param mode Whether the remote device must acknowledge the write.
     * @return Success or the write failure.
     */
    [[nodiscard]] Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode = WriteMode::WITH_RESPONSE) const;

    /**
     * @brief Queues a characteristic write.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param value Borrowed bytes. The async call copies them before returning.
     * @param mode Whether the remote device must acknowledge the write.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Action> WriteAsync(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode = WriteMode::WITH_RESPONSE) const;

    /**
     * @brief Enables or disables updates from a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param enabled Whether future notifications should be received.
     * @return Success or an error from the subscription request.
     */
    [[nodiscard]] Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled = true) const;

    /**
     * @brief Queues a change to characteristic updates.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param enabled Whether future notifications should be received.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Action> SetNotificationsAsync(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled = true) const;

    /**
     * @brief Starts updates from a characteristic by its unique UUID.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Subscription result or lookup error.
     */
    [[nodiscard]] Action Subscribe(std::string_view characteristicUuid) const;

    /**
     * @brief Queues a subscription by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Future containing the subscription result.
     */
    [[nodiscard]] Future<Action> SubscribeAsync(std::string_view characteristicUuid) const;

    /**
     * @brief Starts receiving updates from a characteristic.
     * @param serviceUuid UUID of the containing GATT service.
     * @param characteristicUuid UUID of the characteristic.
     * @return Subscription result.
     */
    [[nodiscard]] Action Subscribe(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const {
        return SetNotifications(serviceUuid, characteristicUuid, true);
    }

    /**
     * @brief Queues a request to start receiving updates from a characteristic.
     * @param serviceUuid UUID of the containing GATT service.
     * @param characteristicUuid UUID of the characteristic.
     * @return Future containing the subscription result.
     */
    [[nodiscard]] Future<Action> SubscribeAsync(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const {
        return SetNotificationsAsync(serviceUuid, characteristicUuid, true);
    }

    /**
     * @brief Stops updates from a characteristic by its unique UUID.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Unsubscription result or lookup error.
     */
    [[nodiscard]] Action Unsubscribe(std::string_view characteristicUuid) const;

    /**
     * @brief Queues an unsubscription by a UUID unique on the connected device.
     * @param characteristicUuid Characteristic UUID in short or full form.
     * @return Future containing the unsubscription result.
     */
    [[nodiscard]] Future<Action> UnsubscribeAsync(std::string_view characteristicUuid) const;

    /**
     * @brief Stops receiving new updates from a characteristic.
     * @param serviceUuid UUID of the containing GATT service.
     * @param characteristicUuid UUID of the characteristic.
     * @return Unsubscription result.
     */
    [[nodiscard]] Action Unsubscribe(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const {
        return SetNotifications(serviceUuid, characteristicUuid, false);
    }

    /**
     * @brief Queues a request to stop receiving new updates from a characteristic.
     * @param serviceUuid UUID of the containing GATT service.
     * @param characteristicUuid UUID of the characteristic.
     * @return Future containing the unsubscription result.
     */
    [[nodiscard]] Future<Action> UnsubscribeAsync(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) const {
        return SetNotificationsAsync(serviceUuid, characteristicUuid, false);
    }

    /**
     * @brief Waits for the next notification from any subscribed characteristic.
     * @param timeout Maximum wait from 0 ms to 60 seconds.
     * @return The oldest queued notification, or a timeout or disconnect error.
     */
    [[nodiscard]] Result<Notification> WaitForNotification(
        std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    /**
     * @brief Registers a notification wait for the connection active at submission.
     * @param timeout Maximum wait from 0 ms to 60 seconds.
     * @return Future containing the result.
     */
    [[nodiscard]] Future<Result<Notification>> WaitForNotificationAsync(
        std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

private:

    /**
     * @brief Shared session state retained by outstanding operations.
     */
    std::shared_ptr<Detail::Session> session_;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_BLUETOOTH_H
